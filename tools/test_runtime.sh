#!/bin/sh
# Runs the platform-neutral runtime unit tests that have runners (#78, #82).
# A suite that prints SKIP is reported as SKIP, never PASS, and fails the run;
# a failing suite keeps the last 20 lines of its output.
set -u
cd "$(dirname "$0")"
pass=0 skip=0 fail=0
run() {
    t=$1; shift
    out=$("$@" 2>&1); rc=$?
    if [ "$rc" -ne 0 ]; then   # a failure outranks any sibling SKIP in its output
        echo "FAIL $t (exit $rc)"; printf '%s\n' "$out" | tail -20
        fail=$((fail + 1))
    elif printf '%s\n' "$out" | grep -Eq '(^|[^A-Za-z_])SKIP(PED)?([^A-Za-z_]|$)|\*\*\*Skipped|Not Run'; then
        echo "SKIP $t"; printf '%s\n' "$out" | grep -E 'SKIP|\*\*\*Skipped|Not Run' | head -5
        skip=$((skip + 1))
    else
        echo "PASS $t"; pass=$((pass + 1))
    fi
}
for t in test_rsx_draw_engine test_texture_layout test_fp_cached_size test_surface_seed test_rsx_prework test_shader_msl test_pad_reports test_player_options_sync test_vdec_stub test_metal_runtime test_sync_stress test_frame_timing test_physics_support test_macos_display_layout test_audio_ring test_lwmutex_contention test_audio_output test_l10n_guest_abi test_metal_bias test_ppu_mem_helpers test_wait_report; do
    run "$t" sh "./$t.sh"
done
run test_patch_frame_step_scale python3 ./test_patch_frame_step_scale.py
run test_patch_boost_window python3 ./test_patch_boost_window.py -v
run test_patch_frame_step python3 ./test_patch_frame_step.py -v
run test_native_job_startup python3 ./test_native_job_startup.py
run test_run_race_fail_closed python3 ./test_run_race_fail_closed.py
run test_tooling_hygiene python3 ./test_tooling_hygiene.py
run test_run_race_env python3 ./test_run_race_env.py
run test_run_race_hud python3 ./test_run_race_hud.py
run test_native_copy python3 ./test_native_copy.py
run test_fifo_pack python3 ./test_fifo_pack.py
run test_ppu_locals python3 ./test_ppu_locals.py
run test_ppu_vperm python3 ./test_ppu_vperm.py
run test_sysutil_username python3 ./test_sysutil_username.py
for t in test_gcm_spu_put_kick test_spu_context_registries test_spu_interpreter_handoff test_ppu_entry_arguments test_trophy_registration test_lwmutex_semantics test_font_hle_nids; do
    run "$t" python3 "../vendor/ps3recomp/tools/$t.py"
done
run test_spu_inventory_ownership python3 ../vendor/ps3recomp/tools/test_spu_program_pipeline.py Pipeline.test_refuses_non_object_inventory
for t in test_gcm_vertex_guard test_gcm_ea2io_range test_gcm_flip_status test_gcm_vblank_queue test_gcm_get_on_release \
    test_gcm_legacy_state_filter test_gcm_nop_runs test_gcm_park_reuse test_gcm_resync_labels \
    test_gcm_walker_prof test_gcm_io_alloc test_gcm_io_mappings test_gcm_flip_stream \
    test_gcm_last_flip_time test_gcm_flip_pacing \
    test_gcm_get_on_jump test_gcm_handler_thread test_gcm_map_flags test_rsx_tiling \
    test_rsx_legacy_effect_methods test_guest_call_completion test_loaded_image_memory test_ppu_dispatch_depth \
    test_ppu_guest_call_stack test_ppu_primary_priority test_ppu_put_store_kick test_ppu_resv_open_count; do
    run "$t" python3 "../vendor/ps3recomp/tools/$t.py"
done
if [ "$skip" -eq 0 ]; then
    echo "$pass PASS, $fail FAIL"
else
    echo "$pass PASS, $skip SKIP, $fail FAIL"
fi
[ $((skip + fail)) -eq 0 ]
