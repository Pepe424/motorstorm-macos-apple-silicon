#!/bin/sh
# Runs the platform-neutral runtime unit tests that have runners (#78, #82).
set -u
cd "$(dirname "$0")"
fail=0
for t in test_rsx_draw_engine test_fp_cached_size test_surface_seed test_rsx_prework test_shader_msl test_pad_reports test_vdec_stub test_metal_runtime test_sync_stress; do
    if sh "./$t.sh" >/dev/null 2>&1; then echo "PASS $t"; else echo "FAIL $t"; fail=1; fi
done
for t in test_gcm_spu_put_kick test_spu_context_registries test_spu_interpreter_handoff test_ppu_entry_arguments test_trophy_registration test_lwmutex_semantics; do
    if python3 "../vendor/ps3recomp/tools/$t.py" >/dev/null 2>&1; then echo "PASS $t"; else echo "FAIL $t"; fail=1; fi
done
exit $fail
