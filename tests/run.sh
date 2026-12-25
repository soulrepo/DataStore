#!/usr/bin/env bash
# tests/run.sh [folder holding pfQuest and pfQuest-turtle]: the store against real Lua 5.0.3, with the
# address and undefined behaviour checkers on, and once as the 32-bit code that ships, where there is a Wine to run it.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/host build/win
lua=tests/lua-5.0.3
if [ ! -d $lua ]; then
    curl -sL https://www.lua.org/ftp/lua-5.0.3.tar.gz -o build/lua.tgz
    echo "1193a61b0e08acaa6eee0eecf29709179ee49c71baebc59b682a25c3b5a45671  build/lua.tgz" | sha256sum -c --quiet
    tar -xzf build/lua.tgz -C tests
fi
src="tests/test.cpp src/store.cpp src/parse.cpp src/blob.cpp"
inc="-I$lua/include -I$lua/src -DDS_HOST_LUA"
lib="$lua/src/lib/lauxlib.c $lua/src/lib/lbaselib.c $lua/src/lib/ltablib.c $lua/src/lib/lstrlib.c $lua/src/lib/lmathlib.c"
build() { # <folder> <gcc> <g++> <flags> <link flags>
    ls $lua/src/*.c $lib | xargs -P 8 -I{} sh -c "$2 -std=gnu89 -w -O2 $4 $inc -c {} -o $1/\$(basename {} .c).o"
    $3 -std=c++17 -O2 -Wall -Wextra $4 -isystem $lua/include -isystem $lua/src -DDS_HOST_LUA $src $1/l*.o -o $1/test.exe $5
}
build build/host gcc g++ "-g -fsanitize=address,undefined -fno-sanitize=alignment" "-lm" &
host=$!
if command -v wine >/dev/null; then
build build/win i686-w64-mingw32-gcc i686-w64-mingw32-g++ "-msse2 -mfpmath=sse -mstackrealign" "-static" &
wait $!
fi
wait $host
ASAN_OPTIONS=detect_leaks=1 build/host/test.exe "$@" > build/host/out 2>&1 & host=$!
win=
if command -v wine >/dev/null; then
WINEDEBUG=-all WINEPREFIX="$PWD/build/wine" WINEDLLOVERRIDES="mscoree,mshtml,winex11.drv,winewayland.drv=" wine build/win/test.exe "$@" > build/win/out 2>&1 & win=$!
fi
ok=0
wait $host || ok=1; echo "== 64-bit, checked"; tail -25 build/host/out
if [ -n "$win" ]; then wait $win || ok=1; echo "== 32-bit"; tail -25 build/win/out; else echo "== 32-bit: no Wine, not run"; fi
exit $ok
