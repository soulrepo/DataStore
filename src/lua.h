// The Lua 5.0 API the store is written against: the client's own copy, at its addresses in WoW.exe
// 1.12.1 (build 5875), or with DS_HOST_LUA the Lua the tests are linked with.
#pragma once
#include <cstddef>
#include <cstdint>

#ifdef DS_HOST_LUA

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <lobject.h>
#include <lstate.h>
#include <ltable.h>
#include <lgc.h>
}
#define LUAFN
namespace lua {
using State = lua_State;
using CFunction = lua_CFunction;
inline const auto checkstack = lua_checkstack;
inline const auto gettop = lua_gettop;
inline const auto settop = lua_settop;
inline const auto pushvalue = lua_pushvalue;
inline const auto remove = lua_remove;
inline const auto type = lua_type;
inline const auto tonumber = lua_tonumber;
inline const auto tostring = lua_tostring;
inline const auto strlen = lua_strlen;
inline const auto touserdata = lua_touserdata;
inline const auto topointer = lua_topointer;
inline const auto pushnil = lua_pushnil;
inline const auto pushnumber = lua_pushnumber;
inline const auto pushlstring = lua_pushlstring;
inline const auto pushboolean = lua_pushboolean;
inline const auto pushlightuserdata = lua_pushlightuserdata;
inline const auto pushcclosure = lua_pushcclosure;
inline const auto rawget = lua_rawget;
inline const auto rawgeti = lua_rawgeti;
inline const auto rawset = lua_rawset;
inline const auto rawseti = lua_rawseti;
inline const auto getmetatable = lua_getmetatable;
inline const auto setmetatable = lua_setmetatable;
inline const auto next = lua_next;
inline const auto pcall = lua_pcall;
inline const auto loadbuffer = luaL_loadbuffer;
inline const auto error = luaL_error;

// lua_newtable, with room for `narray` listed values.
inline void newtable(State *L, int narray) {
    lua_lock(L);
    luaC_checkGC(L);
    sethvalue(L->top, luaH_new(L, narray, 0));
    L->top++;
    lua_unlock(L);
}
}  // namespace lua

#else

#define LUAFN __attribute__((fastcall))
struct lua_State;
namespace lua {
using State = lua_State;
using CFunction = int(LUAFN *)(State *);

template <class F> inline F *at(uintptr_t address) { return reinterpret_cast<F *>(address); }
#define DS_CLIENT(address, result, name, ...) \
    inline const auto name = at<result LUAFN(State *, ##__VA_ARGS__)>(address)
DS_CLIENT(0x6F2F30, int, checkstack, int);
DS_CLIENT(0x6F3070, int, gettop);
DS_CLIENT(0x6F3080, void, settop, int);
DS_CLIENT(0x6F3350, void, pushvalue, int);
DS_CLIENT(0x6F30D0, void, remove, int);
DS_CLIENT(0x6F3400, int, type, int);
DS_CLIENT(0x6F3620, double, tonumber, int);
DS_CLIENT(0x6F3690, const char *, tostring, int);
DS_CLIENT(0x6F36E0, size_t, strlen, int);
DS_CLIENT(0x6F3740, void *, touserdata, int);
DS_CLIENT(0x6F3790, const void *, topointer, int);
DS_CLIENT(0x6F37F0, void, pushnil);
DS_CLIENT(0x6F3810, void, pushnumber, double);
DS_CLIENT(0x6F3840, void, pushlstring, const char *, size_t);
DS_CLIENT(0x6F39F0, void, pushboolean, int);
DS_CLIENT(0x6F3A20, void, pushlightuserdata, void *);
DS_CLIENT(0x6F3920, void, pushcclosure, CFunction, int);
DS_CLIENT(0x6F3B00, void, rawget, int);
DS_CLIENT(0x6F3BC0, void, rawgeti, int, int);
DS_CLIENT(0x6F3EA0, void, rawset, int);
DS_CLIENT(0x6F3F60, void, rawseti, int, int);
DS_CLIENT(0x6F3CF0, int, getmetatable, int);
DS_CLIENT(0x6F4020, int, setmetatable, int);
DS_CLIENT(0x6F4450, int, next, int);
DS_CLIENT(0x6F41A0, int, pcall, int, int, int);
DS_CLIENT(0x6F5690, int, loadbuffer, const char *, size_t, const char *);
#undef DS_CLIENT
inline const auto error = at<int __attribute__((cdecl))(State *, const char *, ...)>(0x6F4940);

// lua_newtable (0x6F3C90) step for step, with room for `narray` listed values.
inline void newtable(State *L, int narray) {
    auto word = [](void *p, int offset) -> uint32_t & {
        return *reinterpret_cast<uint32_t *>(static_cast<char *>(p) + offset);
    };
    void *g = reinterpret_cast<void *>(word(L, 0x10));
    if (word(g, 0x28) >= word(g, 0x24)) at<void LUAFN(State *)>(0x6F7340)(L);
    void *top = reinterpret_cast<void *>(word(L, 0x08));
    word(top, 0) = 5;  // LUA_TTABLE
    word(top, 4) = *reinterpret_cast<uint32_t *>(0xCEEAC0);  // the running addon, as every push
    word(top, 8) = reinterpret_cast<uint32_t>(at<void *LUAFN(State *, int, int)>(0x6FA4F0)(L, narray, 0));
    word(L, 0x08) += 0x10;
}
}  // namespace lua

#define LUA_REGISTRYINDEX (-10000)
#define LUA_GLOBALSINDEX (-10001)
#define LUA_TNIL 0
#define LUA_TNUMBER 3
#define LUA_TSTRING 4
#define LUA_TTABLE 5
#endif

namespace lua {
inline void pop(State *L, int n) { settop(L, -n - 1); }
}  // namespace lua
