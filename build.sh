#!/usr/bin/env bash
# Build DataStore.dll (32-bit) with MinGW.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
# SSE for arithmetic, since the client sets the x87 unit to single precision; the client's calls align
# the stack to 4 bytes only.
i686-w64-mingw32-g++ -std=c++17 -O2 -msse2 -mfpmath=sse -mstackrealign -Wall -Wextra -Werror \
    -shared -static -s -Wl,--kill-at,--no-insert-timestamp -o build/DataStore.dll src/dllmain.cpp src/store.cpp src/parse.cpp src/blob.cpp
ls -l build/DataStore.dll
