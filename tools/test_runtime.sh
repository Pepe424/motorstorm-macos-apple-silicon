#!/bin/sh
# Runs the platform-neutral runtime unit tests that have runners (#78, #82).
set -u
cd "$(dirname "$0")"
fail=0
for t in test_rsx_draw_engine test_fp_cached_size test_surface_seed test_rsx_prework test_shader_msl test_pad_reports test_vdec_stub; do
    if sh "./$t.sh" >/dev/null 2>&1; then echo "PASS $t"; else echo "FAIL $t"; fail=1; fi
done
if python3 ../vendor/ps3recomp/tools/test_gcm_spu_put_kick.py >/dev/null 2>&1; then
    echo "PASS test_gcm_spu_put_kick"
else
    echo "FAIL test_gcm_spu_put_kick"
    fail=1
fi
exit $fail
