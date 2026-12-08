#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
clang++ -std=c++17 -Wall -Wextra port/tests/test_player_options_sync.cpp -o "$test_dir/player_options_sync"
"$test_dir/player_options_sync"
