#!/bin/sh
# Overlay dispatch table tests: plain, TSan and ASan+UBSan. "bench" runs the microbenchmark instead.
set -eu
cd "$(dirname "$0")/../vendor/ps3recomp"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
build() {
  clang -std=gnu17 -O2 "$@" -I include -I runtime/spu -I runtime/platform \
    runtime/spu/tests/test_spu_overlay_cache.c \
    runtime/spu/tests/spu_glue_test_stubs.c runtime/memory/guest_read_sync.c \
    runtime/spu/spu_drain.c runtime/spu/spu_lockstep.c runtime/spu/spu_coherency.c \
    runtime/spu/spu_workload.c runtime/spu/spurs_policy.c \
    runtime/spu/spurs_job.c runtime/spu/spu_tsp_weak.c \
    runtime/spu/spu_vm_pagemap.c runtime/spu/spurs_policy_blob_weak.c \
    runtime/spu/spu_interp.c runtime/spu/spu_lifted_thread.c \
    runtime/syscalls/spu_fallback.c runtime/syscalls/sdk_version_weak.c \
    runtime/platform/win32_compat.c -lpthread -o "$work/test"
}
if [ "${1:-}" = bench ]; then
  build
  "$work/test" bench
  exit
fi
for sanitize in none thread address,undefined; do
  echo "sanitizer: $sanitize"
  if [ "$sanitize" = none ]; then build
  else build -g -fsanitize=$sanitize -fno-sanitize-recover=all; fi
  "$work/test" 2>"$work/log" || { tail -40 "$work/log" >&2; exit 1; }
  if grep -E "WARNING: ThreadSanitizer|runtime error:|ERROR: AddressSanitizer|^FAIL" "$work/log"; then exit 1; fi
done
