Keeps the databases of pfQuest and pfQuest-turtle out of Lua memory in the original 1.12.1 client.

1. Install [VanillaFixes](https://github.com/hannesmann/vanillafixes) if you do not have it.
2. Put `DataStore.dll` next to `WoW.exe` and add a line `DataStore.dll` to `dlls.txt`.
3. Install both [pfQuest](https://github.com/soulrepo/pfQuest) and [pfQuest-turtle](https://github.com/soulrepo/pfQuest-turtle) from these forks: one fork with the other's original leaves the loot list empty.

`DataStore.log`, next to the DLL, names the files it holds. Check your server's rules about DLLs first.
