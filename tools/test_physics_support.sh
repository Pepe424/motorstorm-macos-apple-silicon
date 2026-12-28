#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
clang -std=gnu17 ${CFLAGS:-} -UNDEBUG port/tests/test_physics_support.c -o "$test_dir/physics_support"
"$test_dir/physics_support"
env MOTORSTORM_RETAIL_PHYSICS_PARITY=1 "$test_dir/physics_support" toggle
if env MOTORSTORM_RETAIL_PHYSICS_PARITY=0 "$test_dir/physics_support" toggle; then echo "FAIL parity=0 disabled the fix"; exit 1; fi
if env -u MOTORSTORM_RETAIL_PHYSICS_PARITY "$test_dir/physics_support" toggle; then echo "FAIL fix is off by default"; exit 1; fi
