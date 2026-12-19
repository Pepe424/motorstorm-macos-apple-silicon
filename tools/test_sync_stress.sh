#!/bin/sh
# lv2 sync primitives and cellSyncMutex (upstream 5d3494a9; arm64 memory-model net).
set -eu
cd "$(dirname "$0")/.."
b=build/test-sync-stress
cmake -S vendor/ps3recomp/tests/sync_stress -B "$b" -G Ninja >/dev/null
cmake --build "$b" >/dev/null
ctest --test-dir "$b" --output-on-failure
