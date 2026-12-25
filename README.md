# DataStore for the 1.12.1 client

A DLL that lets an addon keep a large, constant database out of Lua memory, in the original
WoW.exe (build 5875 and clients built on it). It gives addons the same `DataStore` functions as the
`benilla-datastore` mod does in benilla-octo, so an addon made for one works in the other.

Made for the [pfQuest](https://github.com/soulrepo/pfQuest) and
[pfQuest-turtle](https://github.com/soulrepo/pfQuest-turtle) forks that list their data files for it. Install both
together. Lua memory in the world, with only these addons: 149.5 MB with the original pfQuest,
112.7 with the forks alone, 51.3 with the forks and this DLL, which holds 9.8 MB itself.

## Install

Needs [VanillaFixes](https://github.com/hannesmann/vanillafixes). Put `DataStore.dll` from the
[latest release](https://github.com/soulrepo/DataStore/releases/latest) next to
`WoW.exe` and add a line `DataStore.dll` to `dlls.txt`. VanillaFixes asks once whether to load it.

`DataStore.log`, next to the DLL, says "DataStore 1 on" and names each file it holds, or why it left
a file to Lua. To turn it off, take the line out of `dlls.txt`: the addons then load their files as
scripts.

## For an addon

List the data files in the `.toc`, by their path in the addon's folder:

    ## X-DataStore: db\units.lua, db\items.lua

and load them as before. Each must be one assignment of constants, with a number for each record:

    pfDB["units"]["data"] = { [3] = { ["lvl"] = "24-25", ["coords"] = { { 23.8, 39.2, 10, 300 } } }, ... }

The DLL then reads the file as data and runs none of it. `pfDB["units"]["data"][3]` gives the
same table as ever, built when it is asked for. `pairs(t)`, `next(t)` and `rawget` see an empty table.

| Function | |
|---|---|
| `DataStore.ids(t)` | a list of the ids, in order; nil when `t` is not a store |
| `DataStore.pairs(t)` | every id and record; `pairs(t)` for any other table |
| `DataStore.with(t, field, key)` | the ids of the records where `record[field][key]` is set, in order; `key` may be a list, any of which will do; nil when `t` is not a store |
| `DataStore.merge(base, over)` | puts the records of `over` in `base`; one that is `"_"` deletes base's |
| `DataStore.seal(t)` | the addon has changed all it will: of the records read from now on only the last few thousand are held on to |
| `DataStore.usage()` | the number of files held and their size in KB, outside Lua |
| `DataStore.version` | 1 |

`t[3] = {...}` and `t[3] = nil` always work, a change inside a record (`t[3].lvl = "60"`) until
`seal`. After a merge, `base` and `over` share no record: change `base`. Nothing is saved to disk.

## Safety

- An addon can only have its own files read, those in its own `.toc`, and only as they load. No
  function takes a file name, and none writes a file.
- A listed file is never run while it is read as data. The reader takes numbers, strings, `true`,
  `false`, tables and comments. Anything else and the file runs as a script, as without the DLL.
- The DLL hooks two functions of the client: the one that runs a file, and the one that checks which
  functions Lua may call. It lets through its own functions and nothing else. It sends nothing, reads nothing about
  the game, and does not start in a client whose code differs at those places.

A server may have rules about DLLs: check them first.

## Build and test

    ./build.sh                  # MinGW, 32-bit: build/DataStore.dll
    tests/run.sh [AddOns]       # against real Lua 5.0.3, 64-bit with sanitizers and 32-bit in Wine, if installed

With a folder that holds pfQuest and pfQuest-turtle the tests also compare each of their records
with Lua's own.

A pushed tag `v*` builds and tests the DLL on GitHub and publishes it as a release.

## Licence

MIT, see `LICENSE`.
