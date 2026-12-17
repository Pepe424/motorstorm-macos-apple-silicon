#!/bin/sh
set -eu
cd "$(dirname "$0")/../vendor/ps3recomp"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
V=libs/video
clang -std=gnu17 -O1 -g -UNDEBUG -fsanitize=address,undefined \
    -Iinclude -I"$V" -Iruntime \
    "$V/tests/test_rsx_prework.c" "$V/rsx_prework.c" "$V/rsx_dispatch.c" \
    "$V/rsx_fp_decompiler.c" "$V/rsx_vp_decompiler.c" "$V/rsx_texture_layout.c" \
    "$V/rsx_vertex_fetch.c" "$V/rsx_vertex_packed.c" "$V/rsx_vertex_compact.c" \
    runtime/memory/guest_read_sync.c -pthread -lm -o "$test_dir/test"
"$test_dir/test"
