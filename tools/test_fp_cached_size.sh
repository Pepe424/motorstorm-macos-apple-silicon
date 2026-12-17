#!/bin/sh
# Builds and runs the platform-neutral fragment program cached-size test.
# Stub guest_read_sync because the test drives no guest CPU reads.
set -eu
cd "$(dirname "$0")/../vendor/ps3recomp"
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/test_fp_cached_size.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT
cat > "$test_dir/guest_read_sync_stub.c" <<'C'
#include "ps3emu/guest_read_sync.h"
void ps3_gpu_sync_mark(uint32_t address, uint32_t bytes, int dirty) { (void)address; (void)bytes; (void)dirty; }
int ps3_gpu_sync_line_dirty(uint32_t address) { (void)address; return 0; }
uint64_t ps3_gpu_sync_dirty_word(uint32_t address) { (void)address; return 0; }
C
# The test includes rsx_draw_engine.c to exercise private helpers.
V=libs/video
clang -std=gnu17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Iinclude -I"$V" -Iruntime -Ithird_party "$@" \
    "$V/tests/test_fp_cached_size.c" "$V/rsx_dispatch.c" \
    "$V/rsx_fp_decompiler.c" "$V/rsx_vp_decompiler.c" "$V/rsx_texture_layout.c" \
    "$V/rsx_prework.c" "$V/rsx_vertex_fetch.c" "$V/rsx_vertex_packed.c" "$V/rsx_vertex_compact.c" \
    "$test_dir/guest_read_sync_stub.c" -lm -o "$test_dir/test"
"$test_dir/test"
