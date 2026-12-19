#!/bin/sh
# cellVdec callback-only path, including the empty-sequence log limit (#126).
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
clang -std=gnu17 ${CFLAGS:-} -Ivendor/ps3recomp/include \
  vendor/ps3recomp/libs/codec/tests/test_vdec_decode.c \
  vendor/ps3recomp/runtime/memory/guest_read_sync.c -lm -o "$test_dir/vdec"
"$test_dir/vdec" stub
