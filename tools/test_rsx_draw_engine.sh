#!/bin/sh
# Builds and runs the platform-neutral draw-engine unit test (B13, #78).
# guest_read_sync is stubbed: the test drives no guest CPU reads.
set -eu
cd "$(dirname "$0")/../vendor/ps3recomp"
out="${TMPDIR:-/tmp}/test_rsx_draw_engine.$$"
stub="$out.stub.c"
cat > "$stub" <<'C'
#include <stdint.h>
void ps3_gpu_sync_mark(uint32_t address, uint32_t bytes, int dirty) { (void)address; (void)bytes; (void)dirty; }
int ps3_gpu_sync_line_dirty(uint32_t address) { (void)address; return 0; }
C
V=libs/video
clang -O1 -g -w -Iinclude -I$V -Iruntime -Ithird_party "$@" \
    $V/tests/test_rsx_draw_engine.c $V/rsx_draw_engine.c $V/rsx_dispatch.c \
    $V/rsx_fp_decompiler.c $V/rsx_vp_decompiler.c $V/rsx_texture_layout.c \
    $V/rsx_prework.c $V/rsx_vertex_fetch.c $V/rsx_vertex_packed.c $V/rsx_vertex_compact.c "$stub" -o "$out"
status=0
"$out" || status=$?
rm -f "$out" "$stub"; rm -rf "$out.dSYM"
exit $status
