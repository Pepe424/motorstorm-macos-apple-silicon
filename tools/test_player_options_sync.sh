#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
export PS3_GAMEDATA_ROOT="$test_dir/gamedata"
mkdir -p "$PS3_GAMEDATA_ROOT/dev_hdd0/home/00000001/savedata/BLES00000"
clang++ -std=c++17 -Wall -Wextra port/tests/test_player_options_sync.cpp -o "$test_dir/player_options_sync"
"$test_dir/player_options_sync"
