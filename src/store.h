// The tables an addon sees in place of its data files, and the `DataStore` functions over them.
#pragma once
#include <string>

#include "lua.h"
#include "parse.h"

namespace ds {

// Make `DataStore` in this state, unless it has it. The stores of a state before it are dropped.
// False when the client's Lua refused.
bool install(lua::State *L);

// Assign a store over the file's records to the variable it names. False, nothing done, when a table
// on the way to it is not there.
bool assign(lua::State *L, File &&file);

// The memory all stores take outside Lua, in bytes.
size_t bytes();

}  // namespace ds
