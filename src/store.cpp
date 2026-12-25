// A store's table is always empty itself, so every read and write comes here. A record is built when
// asked for and then kept, so a change to it stays, until the addon seals the store: from then on a
// newly built record lives as long as the addon holds it or it is among the last built. What the
// addon writes is kept as it is, sealed or not.
//
// A Lua error leaves a function by longjmp, past destructors. So errors are raised only where no
// object that owns memory is alive; the API calls made while one is can fail only for want of memory.
#include "store.h"

#include <algorithm>
#include <memory>
#include <set>

namespace ds {
namespace {

using lua::State;

// The value that deletes a record in a file merged over another.
constexpr std::string_view DELETED = "_";
// The records a sealed store holds on to: the last built, one to two times this much as encoded, some
// six times that in Lua.
constexpr size_t HELD_BYTES = 256 << 10;

// Where a record is read from.
struct Place {
    int32_t id;
    uint32_t blob, at;
};

struct Store {
    // The files' records in id order, without those the addon has written or deleted.
    std::vector<Place> places;
    std::vector<std::shared_ptr<Blob>> blobs;
    bool sealed = false;
    // Records in the newer of the two held lists, and their size as encoded.
    int newer = 0;
    size_t newer_bytes = 0;

    const Place *place(int32_t id) const {
        auto p = std::lower_bound(places.begin(), places.end(), id, [](const Place &p, int32_t id) { return p.id < id; });
        return p != places.end() && p->id == id ? &*p : nullptr;
    }
    bool deleted(const Place &p) const { return blobs[p.blob]->is_string(p.at, DELETED); }
};

// The parts of a store that are Lua's, in its table's metatable. The addon cannot reach that, for its
// `__metatable` is false.
enum Part {
    SELF = 0,    // the Store, as light userdata
    KEPT = 1,    // what the addon wrote, and what it read before the seal
    RECENT = 2,  // what it read since, held weakly
    HELD = 3,    // two lists of what it read last, the newer first, which hold it strongly
};

std::vector<std::unique_ptr<Store>> stores;

// The store whose table is at `i`, or null.
Store *store_at(State *L, int i) {
    if (lua::type(L, i) != LUA_TTABLE || !lua::getmetatable(L, i)) return nullptr;
    lua::rawgeti(L, -1, SELF);
    void *p = lua::touserdata(L, -1);
    lua::pop(L, 2);
    for (auto &s : stores)
        if (s.get() == p) return s.get();
    return nullptr;
}

void push_part(State *L, int store, Part part) {
    lua::getmetatable(L, store);
    lua::rawgeti(L, -1, part);
    lua::remove(L, -2);
}

void push_string(State *L, std::string_view s) { lua::pushlstring(L, s.data(), s.size()); }

bool id_at(State *L, int i, int32_t &id) { return lua::type(L, i) == LUA_TNUMBER && whole(lua::tonumber(L, i), id); }

std::string_view string_at(State *L, int i) { return {lua::tostring(L, i), lua::strlen(L, i)}; }

bool is_deleted(State *L, int i) { return lua::type(L, i) == LUA_TSTRING && string_at(L, i) == DELETED; }

void push_scalar(State *L, const Blob &b, size_t &at) {
    Scalar s = b.scalar(at);
    if (s.kind == Scalar::BOOL) lua::pushboolean(L, s.num != 0);
    else if (s.kind == Scalar::NUM) lua::pushnumber(L, s.num);
    else push_string(L, b.strings[s.str]);
}

// OP_NEWTABLE's array size, which 5.0 passes as a floating point byte (0x6FD53C).
int array_hint(uint32_t n) {
    int e = 0;
    for (; n >= 8; e++) n = (n + 1) >> 1;
    return int(n << e);
}

// Push the value at `at`, its tables laid out as a constructor in the file would lay them out.
void build(State *L, const Blob &b, size_t &at) {
    if (b.data[at] != TABLE) return push_scalar(L, b, at);
    at++;
    uint32_t nh = b.varint(at), na = b.varint(at);
    // OP_NEWTABLE is told of the listed values alone: 5.0 counts no `[key] =` entry.
    lua::newtable(L, array_hint(na));
    for (; nh > 0; nh--) {
        push_scalar(L, b, at);
        build(L, b, at);
        lua::rawset(L, -3);
    }
    for (uint32_t i = 1; i <= na; i++) {
        build(L, b, at);
        lua::rawseti(L, -2, int(i));
    }
}

// Push the record under the key at `key` of the store whose table is at `t`; both from the bottom.
void get(State *L, Store &s, int t, int key) {
    for (Part part : {KEPT, RECENT}) {
        push_part(L, t, part);
        lua::pushvalue(L, key);
        lua::rawget(L, -2);
        lua::remove(L, -2);
        if (lua::type(L, -1) != LUA_TNIL) return;
        lua::pop(L, 1);
    }
    int32_t id;
    const Place *p = id_at(L, key, id) ? s.place(id) : nullptr;
    if (!p) return lua::pushnil(L);
    const Blob &b = *s.blobs[p->blob];
    size_t at = p->at;
    bool table = b.data[at] == TABLE;
    build(L, b, at);
    if (!table) return;
    int v = lua::gettop(L);
    push_part(L, t, s.sealed ? RECENT : KEPT);
    lua::pushvalue(L, key);
    lua::pushvalue(L, v);
    lua::rawset(L, -3);
    if (s.sealed) {
        push_part(L, t, HELD);
        int held = lua::gettop(L);
        lua::rawgeti(L, held, 1);
        if (s.newer_bytes > HELD_BYTES || lua::type(L, -1) == LUA_TNIL) {
            lua::rawseti(L, held, 2);
            lua::newtable(L, 0);
            lua::pushvalue(L, -1);
            lua::rawseti(L, held, 1);
            s.newer = 0;
            s.newer_bytes = 0;
        }
        s.newer_bytes += at - p->at;
        lua::pushvalue(L, v);
        lua::rawseti(L, -2, ++s.newer);
    }
    lua::settop(L, v);
}

// Set the pair at `key` and `v` in a part, which gets no entry for a nil it does not need.
void put_part(State *L, int t, Part part, int key, int v) {
    push_part(L, t, part);
    bool needed = v != 0 && lua::type(L, v) != LUA_TNIL;
    if (!needed) {
        lua::pushvalue(L, key);
        lua::rawget(L, -2);
        needed = lua::type(L, -1) != LUA_TNIL;
        lua::pop(L, 1);
    }
    if (needed) {
        lua::pushvalue(L, key);
        if (v != 0) lua::pushvalue(L, v);
        else lua::pushnil(L);
        lua::rawset(L, -3);
    }
    lua::pop(L, 1);
}

// Write the pair at `key` and `v`; a `v` of 0 deletes.
void set(State *L, Store &s, int t, int key, int v) {
    int32_t id;
    if (id_at(L, key, id))
        if (const Place *p = s.place(id)) s.places.erase(s.places.begin() + (p - s.places.data()));
    put_part(L, t, RECENT, key, 0);
    put_part(L, t, KEPT, key, v);
}

// The files' records of `over` in place of those of the store `s`, whose table is at `t`.
void lay_over(State *L, Store &s, int t, const Store &over) {
    for (Part part : {KEPT, RECENT}) {
        push_part(L, t, part);
        int p = lua::gettop(L);
        lua::pushnil(L);
        while (lua::next(L, p)) {
            lua::pop(L, 1);
            int32_t id;
            if (id_at(L, p + 1, id) && over.place(id)) {
                lua::pushvalue(L, p + 1);
                lua::pushnil(L);
                lua::rawset(L, p);
            }
        }
        lua::pop(L, 1);
    }
    uint32_t first = uint32_t(s.blobs.size());
    s.blobs.insert(s.blobs.end(), over.blobs.begin(), over.blobs.end());
    std::vector<Place> all;
    all.reserve(s.places.size() + over.places.size());
    auto a = s.places.begin(), end = s.places.end();
    for (const Place &p : over.places) {
        for (; a != end && a->id < p.id; ++a) all.push_back(*a);
        if (a != end && a->id == p.id) ++a;
        if (!over.deleted(p)) all.push_back({p.id, p.blob + first, p.at});
    }
    all.insert(all.end(), a, end);
    all.shrink_to_fit();
    s.places = std::move(all);
}

const char *merge(State *L) {
    if (lua::type(L, 1) != LUA_TTABLE || lua::type(L, 2) != LUA_TTABLE) return "Usage: DataStore.merge(table, table)";
    Store *base = store_at(L, 1), *over = store_at(L, 2);
    if (lua::topointer(L, 1) == lua::topointer(L, 2)) return "a store merged into itself";
    if (base && over) {
        lay_over(L, *base, 1, *over);
    } else if (over) {
        for (size_t i = 0; i < over->places.size(); i++) {
            const Place p = over->places[i];
            lua::pushnumber(L, p.id);
            if (over->deleted(p)) lua::pushnil(L);
            else get(L, *over, 2, 3);
            lua::rawset(L, 1);
        }
    }
    if (over) push_part(L, 2, KEPT);
    else lua::pushvalue(L, 2);
    lua::pushnil(L);
    while (lua::next(L, 3)) {
        int v = is_deleted(L, 5) ? 0 : 5;
        if (base) {
            set(L, *base, 1, 4, v);
        } else {
            lua::pushvalue(L, 4);
            if (v != 0) lua::pushvalue(L, v);
            else lua::pushnil(L);
            lua::rawset(L, 1);
        }
        lua::pop(L, 1);
    }
    return nullptr;
}

void push_ids(State *L, const std::set<int32_t> &ids) {
    lua::newtable(L, 0);
    int i = 0;
    for (int32_t id : ids) {
        lua::pushnumber(L, id);
        lua::rawseti(L, -2, ++i);
    }
}

// Push the ids of the records of the store at 1 that hold the key at 3, or any in that list, in their
// table under the string at 2.
void with(State *L, const Store &s) {
    std::vector<double> numbers;
    if (lua::type(L, 3) == LUA_TNUMBER) {
        numbers.push_back(lua::tonumber(L, 3));
    } else if (lua::type(L, 3) == LUA_TTABLE) {
        lua::pushnil(L);
        while (lua::next(L, 3)) {
            if (lua::type(L, -1) == LUA_TNUMBER) numbers.push_back(lua::tonumber(L, -1));
            lua::pop(L, 1);
        }
    }
    const Keys keys(std::move(numbers));
    std::string_view field = string_at(L, 2);
    std::vector<int64_t> names;
    for (auto &b : s.blobs) names.push_back(b->string(field));
    std::set<int32_t> found;
    for (const Place &p : s.places)
        if (names[p.blob] >= 0 && s.blobs[p.blob]->has(p.at, uint32_t(names[p.blob]), keys)) found.insert(found.end(), p.id);
    push_part(L, 1, KEPT);
    int kept = lua::gettop(L);
    lua::pushnil(L);
    while (lua::next(L, kept)) {
        int record = kept + 2;
        int32_t id;
        if (id_at(L, kept + 1, id)) {
            bool has = false;
            if (lua::type(L, record) == LUA_TTABLE) {
                lua::pushvalue(L, 2);
                lua::rawget(L, record);
                if (lua::type(L, -1) == LUA_TTABLE) {
                    for (size_t i = 0; i < keys.all.size() && !has; i++) {
                        lua::pushnumber(L, keys.all[i]);
                        lua::rawget(L, record + 1);
                        has = lua::type(L, -1) != LUA_TNIL;
                        lua::pop(L, 1);
                    }
                }
            }
            if (has) found.insert(id);
            else found.erase(id);
        }
        lua::settop(L, kept + 1);
    }
    push_ids(L, found);
}

// Push the keys of the store at 1, the ids in order.
void ids(State *L, const Store &s) {
    std::set<int32_t> ids;
    for (const Place &p : s.places) ids.insert(ids.end(), p.id);
    push_part(L, 1, KEPT);
    int kept = lua::gettop(L);
    int32_t id;
    for (lua::pushnil(L); lua::next(L, kept); lua::pop(L, 1))
        if (id_at(L, kept + 1, id)) ids.insert(id);
    push_ids(L, ids);
    int list = lua::gettop(L), i = int(ids.size());
    for (lua::pushnil(L); lua::next(L, kept); lua::pop(L, 1)) {
        if (id_at(L, list + 1, id)) continue;
        lua::pushvalue(L, list + 1);
        lua::rawseti(L, list, ++i);
    }
    lua::settop(L, list);
}

// ---- What Lua calls. ----

// Room for the deepest record, a key and a value for each table in it, and for the work around it.
void need_stack(State *L) {
    if (!lua::checkstack(L, 3 * MAX_DEPTH + 40)) lua::error(L, "stack overflow");
}

int LUAFN l_index(State *L) {
    lua::settop(L, 2);
    Store *s = store_at(L, 1);
    if (!s) return lua::error(L, "not a data store");
    need_stack(L);
    get(L, *s, 1, 2);
    return 1;
}

int LUAFN l_newindex(State *L) {
    lua::settop(L, 3);
    Store *s = store_at(L, 1);
    if (!s) return lua::error(L, "not a data store");
    set(L, *s, 1, 2, 3);
    return 0;
}

int LUAFN l_ids(State *L) {
    lua::settop(L, 1);
    if (lua::type(L, 1) != LUA_TTABLE) return lua::error(L, "Usage: DataStore.ids(table)");
    Store *s = store_at(L, 1);
    if (s) ids(L, *s);
    else lua::pushnil(L);
    return 1;
}

int LUAFN l_merge(State *L) {
    lua::settop(L, 2);
    need_stack(L);
    const char *wrong = merge(L);
    if (wrong) return lua::error(L, "%s", wrong);
    return 0;
}

int LUAFN l_seal(State *L) {
    lua::settop(L, 1);
    if (lua::type(L, 1) != LUA_TTABLE) return lua::error(L, "Usage: DataStore.seal(table)");
    if (Store *s = store_at(L, 1)) s->sealed = true;
    return 0;
}

int LUAFN l_with(State *L) {
    lua::settop(L, 3);
    if (lua::type(L, 1) != LUA_TTABLE || lua::type(L, 2) != LUA_TSTRING)
        return lua::error(L, "Usage: DataStore.with(table, \"field\", key or list)");
    Store *s = store_at(L, 1);
    if (s) with(L, *s);
    else lua::pushnil(L);
    return 1;
}

int LUAFN l_usage(State *L) {
    std::set<const Blob *> blobs;
    for (auto &s : stores)
        for (auto &b : s->blobs) blobs.insert(b.get());
    lua::pushnumber(L, double(blobs.size()));
    lua::pushnumber(L, double(bytes() / 1024));
    return 2;
}

// DataStore.pairs(t): every id and record of a store, in id order; any other table as pairs has it.
constexpr char PAIRS[] = R"(local pairs, ids = pairs, DataStore.ids
function DataStore.pairs(t)
  local list = ids(t)
  if not list then return pairs(t) end
  local i = 0
  return function()
    while true do
      i = i + 1
      local id = list[i]
      if id == nil then return nil end
      local record = t[id]
      if record ~= nil then return id, record end
    end
  end
end)";

// In the registry of a state that has been set up.
constexpr std::string_view MARK = "DataStore.installed";

void set_function(State *L, std::string_view name, lua::CFunction f) {
    push_string(L, name);
    lua::pushcclosure(L, f, 0);
    lua::rawset(L, -3);
}

int LUAFN do_install(State *L) {
    push_string(L, "DataStore");
    lua::newtable(L, 0);
    push_string(L, "version");
    lua::pushnumber(L, 1);
    lua::rawset(L, -3);
    set_function(L, "ids", l_ids);
    set_function(L, "merge", l_merge);
    set_function(L, "seal", l_seal);
    set_function(L, "with", l_with);
    set_function(L, "usage", l_usage);
    lua::rawset(L, LUA_GLOBALSINDEX);
    if (lua::loadbuffer(L, PAIRS, sizeof PAIRS - 1, "=DataStore")) return lua::error(L, "%s", lua::tostring(L, -1));
    if (lua::pcall(L, 0, 0, 0)) return lua::error(L, "%s", lua::tostring(L, -1));
    return 0;
}

File *pending;

int LUAFN do_assign(State *L) {
    File &file = *pending;
    lua::pushvalue(L, LUA_GLOBALSINDEX);
    for (size_t i = 0; i + 1 < file.path.size(); i++) {
        push_string(L, file.path[i]);
        lua::rawget(L, -2);
        lua::remove(L, -2);
        if (lua::type(L, -1) != LUA_TTABLE) return 0;
    }
    push_string(L, file.path.back());
    lua::newtable(L, 0);
    lua::newtable(L, 0);  // its metatable, filled before it is set
    Store *s = stores.back().get();
    lua::pushlightuserdata(L, s);
    lua::rawseti(L, -2, SELF);
    lua::newtable(L, 0);
    lua::rawseti(L, -2, KEPT);
    lua::newtable(L, 0);
    lua::newtable(L, 0);
    push_string(L, "__mode");
    push_string(L, "v");
    lua::rawset(L, -3);
    lua::setmetatable(L, -2);
    lua::rawseti(L, -2, RECENT);
    lua::newtable(L, 0);
    lua::rawseti(L, -2, HELD);
    set_function(L, "__index", l_index);
    set_function(L, "__newindex", l_newindex);
    push_string(L, "__metatable");
    lua::pushboolean(L, 0);
    lua::rawset(L, -3);
    lua::setmetatable(L, -2);
    lua::rawset(L, -3);
    lua::pushboolean(L, 1);
    return 1;
}

}  // namespace

size_t bytes() {
    std::set<const Blob *> blobs;
    size_t n = 0;
    for (auto &s : stores) {
        n += s->places.capacity() * sizeof(Place);
        for (auto &b : s->blobs)
            if (blobs.insert(b.get()).second) n += b->bytes();
    }
    return n;
}

bool install(State *L) {
    push_string(L, MARK);
    lua::rawget(L, LUA_REGISTRYINDEX);
    bool there = lua::type(L, -1) != LUA_TNIL;
    lua::pop(L, 1);
    if (there) return true;
    stores.clear();
    int top = lua::gettop(L);
    lua::pushcclosure(L, do_install, 0);
    bool done = lua::pcall(L, 0, 0, 0) == 0;
    lua::settop(L, top);
    if (!done) return false;
    push_string(L, MARK);
    lua::pushboolean(L, 1);
    lua::rawset(L, LUA_REGISTRYINDEX);
    return true;
}

bool assign(State *L, File &&file) {
    auto s = std::make_unique<Store>();
    s->places.reserve(file.records.size());
    for (auto &[id, at] : file.records) s->places.push_back({id, 0, at});
    s->blobs.push_back(std::make_shared<Blob>(std::move(file.blob)));
    stores.push_back(std::move(s));
    pending = &file;
    int top = lua::gettop(L);
    lua::pushcclosure(L, do_assign, 0);
    bool done = lua::pcall(L, 0, 1, 0) == 0 && lua::type(L, -1) != LUA_TNIL;
    lua::settop(L, top);
    pending = nullptr;
    if (!done) stores.pop_back();
    return done;
}

}  // namespace ds
