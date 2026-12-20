#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
clang -std=gnu17 ${CFLAGS:-} -UNDEBUG port/tests/test_frame_timing.c -o "$test_dir/frame_timing"
"$test_dir/frame_timing"
