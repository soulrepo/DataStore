// The store against Lua 5.0.3's own result for the same files. test [folder holding pfQuest and pfQuest-turtle]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../src/store.h"

static int checks, failures;
#define CHECK(ok, ...)                                             \
    do {                                                           \
        checks++;                                                  \
        if (!(ok)) {                                               \
            failures++;                                            \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);       \
            std::printf(__VA_ARGS__);                              \
            std::printf("\n");                                     \
        }                                                          \
    } while (0)

// ALL(t) writes a table out whole, ids in order and each record's entries as `pairs` walks them.
static const char DUMP[] = R"(
    local function dump(v)
        if type(v) == 'number' then return string.format('%.17g', v) end
        if type(v) ~= 'table' then return type(v) .. ':' .. tostring(v) end
        local s = {}
        for k, w in pairs(v) do table.insert(s, dump(k) .. '=' .. dump(w) .. ';') end
        return '{' .. table.concat(s) .. '}'
    end
    function ALL(t)
        local ids, out = {}, {}
        for id in DataStore.pairs(t) do table.insert(ids, id) end
        table.sort(ids)
        for _, id in ipairs(ids) do table.insert(out, id .. ' ' .. dump(t[id])) end
        return table.concat(out, '\n')
    end
    function NEW() DB = { u = {}, o = {} } end
    NEW()
)";

struct Script {
    lua_State *L = lua_open();
    Script() {
        luaopen_base(L);
        luaopen_table(L);
        luaopen_string(L);
        luaopen_math(L);
        lua_settop(L, 0);
        CHECK(ds::install(L) && ds::install(L), "install");
        run(DUMP);
    }
    ~Script() { lua_close(L); }
    // The error of `src`, or "".
    std::string attempt(const std::string &src) {
        std::string e;
        if (luaL_loadbuffer(L, src.data(), src.size(), "@x") || lua_pcall(L, 0, 0, 0)) {
            e = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
        }
        lua_settop(L, 0);
        return e;
    }
    void run(const std::string &src) {
        std::string e = attempt(src);
        CHECK(e.empty(), "%s", e.c_str());
    }
    void store(const std::string &src) {
        ds::File file;
        std::string why;
        bool read = ds::parse(src.data(), src.size(), std::strtod, file, why);
        CHECK(read, "%s", why.c_str());
        if (read) CHECK(ds::assign(L, std::move(file)), "assign");
        CHECK(lua_gettop(L) == 0, "%d left on the stack", lua_gettop(L));
    }
    std::string all(const std::string &table) {
        std::string src = "return ALL(" + table + ")";
        std::string out;
        if (luaL_loadbuffer(L, src.data(), src.size(), "@x") || lua_pcall(L, 0, 1, 0)) CHECK(false, "%s", lua_tostring(L, -1));
        else out.assign(lua_tostring(L, -1), lua_strlen(L, -1));
        lua_settop(L, 0);
        return out;
    }
};

static bool reads(const std::string &src) {
    ds::File file;
    std::string why;
    return ds::parse(src.data(), src.size(), std::strtod, file, why);
}

static const char UNITS[] = R"(-- a comment
DB["u"]["data"] = {
  [3] = { ["coords"] = { [1] = { 23.8, 39.2, 10, 300 }, [2] = { -0.5, .25, 1e3, 0.1234567 }, }, ["lvl"] = "24-25" },
  [4] = "_", [7] = {}, [9] = { ["fac"] = 'AH'; ["U"] = { [1046] = 0.02, [5] = 1, [12] = 3 }, ["on"] = true, ["off"] = false },
  [12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, "ten", { 11 } }, -- the end
  [-5] = { ["lvl"] = "café" }, [7] = { ["again"] = 1 },
}
)";
static const char TURTLE[] = R"(DB["u"]["turtle"] = { [3] = "_", [4] = { ["U"] = { [8] = 1 } }, [9] = { ["U"] = { [5] = 2 } }, [12] = { ["x"] = 1 }, [50] = { ["U"] = { [5] = 9 } }, [60] = "_" })";

static void a_store_reads_as_the_table_the_script_makes() {
    Script s;
    s.run(UNITS);
    s.run("RUN = DB.u.data");
    std::string ran = s.all("RUN");
    CHECK(ran.find("23.8") != std::string::npos, "%s", ran.c_str());
    s.store(UNITS);
    s.run("assert(DB.u.data ~= RUN and type(DB.u.data) == 'table' and next(DB.u.data) == nil)");
    CHECK(s.all("DB.u.data") == ran, "%s\n%s", ran.c_str(), s.all("DB.u.data").c_str());
    s.run("assert(DB.u.data[99] == nil and DB.u.data.x == nil and DB.u.data[3.5] == nil and DB.u.data['3'] == nil)");
    s.run("local n, kb = DataStore.usage() assert(n == 1 and kb >= 0 and DataStore.version == 1)");
}

static void a_table_that_is_not_there_is_left_alone() {
    Script s;
    ds::File file;
    std::string why, src = "Nowhere['x'].y = { [1] = {} }";
    CHECK(ds::parse(src.data(), src.size(), std::strtod, file, why), "%s", why.c_str());
    CHECK(!ds::assign(s.L, std::move(file)), "assigned to nowhere");
    s.run("assert(Nowhere == nil and DataStore.usage() == 0)");
    s.store("\xef\xbb\xbfPlain = { [1] = { 5 } };\n-- end");
    s.run("assert(DataStore.ids(Plain) and Plain[1][1] == 5)");
}

static void anything_but_constants_is_refused() {
    for (const char *src : {
             "", "DB", "DB = 5", "DB = {", "DB = {} x = 1", "DB = {} os.exit()", "local DB = {}", "return {}", "f()",
             "DB = { [1] = f() }", "DB = { [1] = x }", "DB = { [1] = 1 + 1 }", "DB = { [1] = nil }",
             "DB = { [1] = function() end }", "DB = { [1] = \"a\" .. \"b\" }", "DB = { [1] = \"\\n\" }",
             "DB = { [1] = \"a\nb\" }", "DB = { [1] = [[a]] }", "DB = { [1] = 0x10 }", "DB = { [1] = 1e999 }",
             "DB = { [1] = 1e-320 }", "DB = { [1] = 1.2.3 }", "DB = { [1] = - }", "DB = { [1] = -0 }",
             "DB = { [1] = -.0e3 }", "DB = { [1] = 1e }", "DB = { [1] = 1e+ }", "DB = { [1] = . }", "DB = { [1] = inf }",
             "DB = { [1] = nan }", "DB = { 1, 2 }", "DB = { [1] = { 1, [2] = 3 } }", "DB = { [\"a\"] = 1 }",
             "DB = { [1.5] = 1 }", "DB = { [1] = 2 [3] = 4 }", "DB = { [1] = { a = 1 } }", "DB = { [1] = {} } --[[ x ]]",
             "DB[x] = {}", "DB[1] = {}", "DB:f{}", "DB, x = {}", "DB = { [1] = \"open }", "DB = { [99999999999] = 1 }",
         })
        CHECK(!reads(src), "taken: %s", src);
    CHECK(!reads(std::string("DB = {}\0", 8)) && !reads(std::string("\0", 1)), "a zero byte");
    auto deep = [](size_t n) { return "DB = { [1] = " + std::string(n, '{') + std::string(n, '}') + " }"; };
    CHECK(reads(deep(16)) && !reads(deep(17)) && !reads(deep(1000000)), "depth");
}

static void the_deepest_record_builds() {
    Script s;
    std::string open, close;
    for (int i = 0; i < 16; i++) open += "{ [1] = ", close += " }";
    std::string src = "DB['u']['data'] = { [1] = " + open + "'x'" + close + " }";
    s.run(src);
    std::string ran = s.all("DB.u.data");
    s.store(src);
    CHECK(s.all("DB.u.data") == ran, "deep");
}

static void a_number_reads_as_the_script_reads_it() {
    Script s;
    std::string list = "0, 00, 007, 1., .5, -.5, - 5, 0.0001, 0.00001, 999999999, 1000000000, 2147483648, 99999.9999, "
                       "123456.7891, 1e3, 1E-3, -2.5e+2, 0.1234567890123456789, 4.35, 1.005";
    int64_t n = 1;
    for (int i = 0; i < 60000; i++) {
        n = n * 48271 % 2147483647;
        int64_t limit = 1;
        for (int k = 0; k < 1 + i % 9; k++) limit *= 10;
        std::string d = std::to_string(n % limit);
        if (d.size() < 5) d.insert(0, 5 - d.size(), '0');
        d.insert(d.size() - (i / 9) % 5, ".");
        list += ", " + d;
    }
    s.run("RUN = { " + list + " }");
    s.store("DB[\"u\"][\"data\"] = { [1] = { " + list + " } }");
    s.run("local l = DB.u.data[1] assert(table.getn(l) == table.getn(RUN) and table.getn(l) > 60000) "
          "for i, v in ipairs(RUN) do if l[i] ~= v or 1 / l[i] ~= 1 / v then error(i .. ' ' .. 1 / v .. ' ' .. 1 / l[i]) end end");
}

static void a_sealed_store_holds_a_bounded_number_of_records() {
    Script s;
    std::string src = "DB[\"u\"][\"data\"] = {", record;
    for (int i = 0; i < 50; i++) record += "7, ";
    for (int id = 1; id <= 20000; id++) src += "[" + std::to_string(id) + "] = { " + record + "},";
    s.store(src + "}");
    s.run(R"(
        local t = DB.u.data
        DataStore.seal(t)
        local seen = setmetatable({}, { __mode = 'k' })
        for id = 1, 20000 do assert(table.getn(t[id]) == 50) seen[t[id]] = id end
        collectgarbage()
        local n, low = 0, 20000
        for _, id in pairs(seen) do n = n + 1 low = math.min(low, id) end
        assert(n > 2000 and n < 6000 and low == 20001 - n, n .. ' from ' .. low)
    )");
}

static void a_damaged_file_is_refused_or_reads_as_the_script_does(int rounds) {
    Script s;
    uint64_t seed = 0x9e3779b97f4a7c15;
    auto roll = [&](size_t n) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return size_t(seed % n);
    };
    static const char ODD[] = "{}[]=,;\"'-.0123456789eE _\\\n\0xXtf\xff";
    const std::string odd(ODD, sizeof ODD - 1);
    int taken = 0, refused = 0;
    for (int i = 0; i < rounds; i++) {
        std::string b = UNITS;
        for (size_t n = 1 + roll(3); n > 0 && !b.empty(); n--) {
            size_t at = roll(b.size());
            switch (roll(5)) {
            case 0: b.erase(at, 1); break;
            case 1: b.insert(at, 1, odd[roll(odd.size())]); break;
            case 2: b[at] = odd[roll(odd.size())]; break;
            case 3: b.erase(at, roll(40)); break;
            default:
                if (roll(8) == 0) b.resize(at ? at : 1);
                else b[at] ^= char(1 << roll(8));
            }
        }
        ds::File file;
        std::string why;
        if (!ds::parse(b.data(), b.size(), std::strtod, file, why)) {
            refused++;
            continue;
        }
        if (file.path != std::vector<std::string>{"DB", "u", "data"}) continue;
        taken++;
        s.run("NEW()");
        std::string e = s.attempt(b);
        CHECK(e.empty(), "taken, but Lua says %s: %s", e.c_str(), b.c_str());
        std::string ran = s.all("DB.u.data");
        s.run("NEW()");
        CHECK(ds::assign(s.L, std::move(file)), "assign");
        CHECK(s.all("DB.u.data") == ran, "%s", b.c_str());
    }
    CHECK(taken > rounds / 20 && refused > rounds / 20, "%d taken, %d refused", taken, refused);
}

static void a_store_keeps_what_is_written_and_forgets_what_is_only_read() {
    Script s;
    s.store(UNITS);
    s.run(R"(
        local t = DB.u.data
        t[3].lvl = '60'  t[4] = nil  t[100] = { new = 1 }  t.name = 'x'
        collectgarbage()
        assert(t[3].lvl == '60' and t[3] == t[3] and t[4] == nil and t[100].new == 1 and t.name == 'x')
        t[4] = 'back' assert(t[4] == 'back') t[4] = nil assert(t[4] == nil)
        t[100] = nil assert(t[100] == nil)
        DataStore.seal(t)
        assert(t[9] == t[9] and t[9].fac == 'AH')
        t[9] = { fac = 'H' } collectgarbage() assert(t[9].fac == 'H')
        assert(t[3].lvl == '60')
        t.name = 'y' t[2.5] = 1
        local ids = DataStore.ids(t)
        assert(table.getn(ids) == 7 and ids[1] == -5 and ids[5] == 12 and t[ids[6]] and t[ids[7]])
        assert(not pcall(function() t[nil] = 1 end))
        assert(getmetatable(t) == false and not pcall(setmetatable, t, {}))
        for _, f in ipairs({ DataStore.ids, DataStore.seal, DataStore.with, DataStore.merge }) do
            assert(not pcall(f) and not pcall(f, 1) and not pcall(f, 'x', 'y'))
        end
        assert(not pcall(DataStore.with, t, 5, 5))
    )");
}

static void a_merge_is_the_loop_over_two_tables() {
    const char *before = "local b, o = DB.u.data, DB.u.turtle b[12].y = 5 b[7] = nil b[4] = nil b[200] = { a = 1 } "
                         "o[9].U[77] = 1 o[12] = nil o[7] = '_' o[50] = nil o[70] = { z = 1 } o[-5] = '_' o[4].q = 1";
    const char *after = "local b = DB.u.data b[50] = { late = 1 } b[9].z = 2 b[4] = nil";
    std::string merged, changed;
    {
        Script s;
        s.run(UNITS);
        s.run(TURTLE);
        s.run(before);
        s.run("for k, v in pairs(DB.u.turtle) do if v == '_' then DB.u.data[k] = nil else DB.u.data[k] = v end end");
        merged = s.all("DB.u.data");
        s.run(after);
        changed = s.all("DB.u.data");
    }
    for (int which = 0; which < 4; which++) {
        Script s;
        which & 1 ? s.store(UNITS) : s.run(UNITS);
        which & 2 ? s.store(TURTLE) : s.run(TURTLE);
        s.run(before);
        s.run("DataStore.merge(DB.u.data, DB.u.turtle)");
        CHECK(s.all("DB.u.data") == merged, "%d:\n%s\n%s", which, merged.c_str(), s.all("DB.u.data").c_str());
        s.run(after);
        CHECK(s.all("DB.u.data") == changed, "%d after", which);
        s.run("assert(not pcall(DataStore.merge, DB.u.data, DB.u.data))");
    }
}

static void with_finds_the_records_a_loop_finds() {
    Script s;
    s.store(UNITS);
    s.store(TURTLE);
    s.run(R"(
        DB.u.data[7] = { U = { [5] = 1 } }
        DataStore.merge(DB.u.data, DB.u.turtle)
        for _, key in ipairs({ 5, 8, 1046, 1, 99 }) do
            local loop = {}
            for id, r in DataStore.pairs(DB.u.data) do if type(r) == 'table' and r.U and r.U[key] then table.insert(loop, id) end end
            assert(table.concat(loop, ' ') == table.concat(DataStore.with(DB.u.data, 'U', key), ' '), key)
        end
        assert(table.concat(DataStore.with(DB.u.data, 'U', 5), ' ') == '7 9 50')
        assert(table.concat(DataStore.with(DB.u.data, 'U', { 1046, 5, 5, 'x' }), ' ') == '7 9 50')
        assert(table.concat(DataStore.with(DB.u.data, 'U', { 1, 5, 8 }), ' ') == '4 7 9 50')
        assert(table.getn(DataStore.with(DB.u.data, 'U', {})) == 0)
        assert(DataStore.with({}, 'U', 5) == nil and DataStore.ids({}) == nil)
    )");
    s.run("NEW()");
    s.store(R"(DB["u"]["data"] = { [1] = { ["U"] = { [1e3] = 1 } }, [2] = { ["U"] = { [1000.0] = 1 } },
        [3] = { ["U"] = { [1000] = { 1, { 2 } }, ["1000"] = true } }, [4] = { ["U"] = { 7, 8, 9 } },
        [5] = { ["U"] = { [-3] = 1, [2.5] = false } }, [6] = { ["U"] = { ["2.5"] = 1 } },
        [7] = { ["U"] = 1000 }, [8] = "U", [9] = { [1000] = 1 }, [10] = { ["U"] = { [3000000000] = 1 } } })");
    s.run(R"(
        local function has(k) return table.concat(DataStore.with(DB.u.data, 'U', k), ' ') end
        for _, t in ipairs({ { 1000, '1 2 3' }, { 3, '4' }, { 4, '' }, { 0, '' }, { -3, '5' }, { 2.5, '5' },
            { 3000000000, '10' }, { { 2.5, 2, 1000 }, '1 2 3 4 5' }, { 1 / 0, '' }, { 0 / 0, '' }, { '1000', '' } }) do
            assert(has(t[1]) == t[2], tostring(t[1]) .. ': ' .. has(t[1]))
        end
    )");
}

static void a_new_state_starts_without_stores() {
    { Script s; s.store(UNITS); }
    Script s;
    CHECK(ds::bytes() == 0, "%zu bytes left", ds::bytes());
}

static std::string slurp(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    CHECK(bool(f), "no %s", path.c_str());
    return {std::istreambuf_iterator<char>(f), {}};
}

static void pfquests_own_files_read_as_the_script_makes_them(const std::string &root) {
    size_t plain_kb = 0, store_kb = 0, outside = 0;
    for (std::string db : {"units", "objects", "items", "refloot"}) {
        std::string merged, sources[2] = {slurp(root + "/pfQuest/db/" + db + ".lua"), slurp(root + "/pfQuest-turtle/db/" + db + "-turtle.lua")};
        std::string dumps[2];
        for (int stores = 0; stores < 2; stores++) {
            Script s;
            s.run("pfDB = { units = {}, objects = {}, items = {}, refloot = {} } collectgarbage()");
            int before = lua_getgccount(s.L);
            auto at = std::chrono::steady_clock::now();
            for (auto &src : sources) stores ? s.store(src) : s.run(src);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - at).count();
            s.run("collectgarbage()");
            size_t kb = lua_getgccount(s.L) - before;
            (stores ? store_kb : plain_kb) += kb;
            if (stores) outside += ds::bytes() / 1024;
            for (std::string t : {"data", "data-turtle"}) dumps[stores] += s.all("pfDB['" + db + "']['" + t + "']") + "\n--\n";
            s.run("DataStore.merge(pfDB['" + db + "'].data, pfDB['" + db + "']['data-turtle'])");
            dumps[stores] += s.all("pfDB['" + db + "'].data");
            std::printf("%s as %s: %.0f ms, %zu KB of Lua memory\n", db.c_str(), stores ? "stores" : "tables", ms, kb);
        }
        CHECK(dumps[0] == dumps[1], "%s differs", db.c_str());
        std::printf("%s: %zu lines the same\n", db.c_str(), size_t(std::count(dumps[0].begin(), dumps[0].end(), '\n')));
    }
    std::printf("in all: %zu KB as tables; as stores %zu KB, and %zu KB outside Lua\n", plain_kb, store_kb, outside);
}

int main(int argc, char **argv) {
    a_store_reads_as_the_table_the_script_makes();
    a_table_that_is_not_there_is_left_alone();
    anything_but_constants_is_refused();
    the_deepest_record_builds();
    a_number_reads_as_the_script_reads_it();
    a_sealed_store_holds_a_bounded_number_of_records();
    a_damaged_file_is_refused_or_reads_as_the_script_does(40000);
    a_store_keeps_what_is_written_and_forgets_what_is_only_read();
    a_merge_is_the_loop_over_two_tables();
    with_finds_the_records_a_loop_finds();
    a_new_state_starts_without_stores();
    if (argc > 1) pfquests_own_files_read_as_the_script_makes_them(argv[1]);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
