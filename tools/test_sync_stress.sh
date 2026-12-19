#!/bin/sh
# lv2 sync primitives and cellSyncMutex (upstream 5d3494a9; arm64 memory-model net).
set -eu
cd "$(dirname "$0")/.."
b=build/test-sync-stress
mkdir -p "$b"
{ cmake -S vendor/ps3recomp/tests/sync_stress -B "$b" -G Ninja && cmake --build "$b"; } \
    >"$b/runner-build.log" 2>&1 || { tail -20 "$b/runner-build.log"; exit 1; }
ctest --test-dir "$b" --output-on-failure --no-tests=error
