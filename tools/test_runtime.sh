#!/bin/sh
# Runs the platform-neutral runtime unit tests that have runners (#78, #82).
set -u
cd "$(dirname "$0")"
fail=0
for t in test_rsx_draw_engine test_fp_cached_size test_surface_seed; do
    if sh "./$t.sh" >/dev/null 2>&1; then echo "PASS $t"; else echo "FAIL $t"; fail=1; fi
done
exit $fail
