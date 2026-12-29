#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../vendor/ps3recomp/libs/video/rsx_metal_display_layout.h"
#include "../frame_timing.h"

static void test_resolution_presets(void)
{
    int preset = -1, from_env = -1;
    // Default with neither env nor saved preference -> Full HD (1.5x)
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, NULL, &preset, &from_env) - 1.5f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_FHD && from_env == 0);

    // Persisted presets: HD, Full HD, QHD, 4K
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "hd", &preset, &from_env) - 1.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_HD && from_env == 0);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "fhd", &preset, &from_env) - 1.5f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_FHD && from_env == 0);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "qhd", &preset, &from_env) - 2.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_QHD && from_env == 0);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "1440p", &preset, &from_env) - 2.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_QHD && from_env == 0);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "2.0", &preset, &from_env) - 2.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_QHD && from_env == 0);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "4k", &preset, &from_env) - 3.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_4K && from_env == 0);

    // Unsupported saved values rejected back to Full HD
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "5k", &preset, &from_env) - 1.5f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_FHD);
    assert(fabsf(rsx_metal_resolve_res_scale(NULL, "bogus", &preset, &from_env) - 1.5f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_FHD);

    // Explicit env override takes precedence over saved preset
    assert(fabsf(rsx_metal_resolve_res_scale("2", "hd", &preset, &from_env) - 2.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_QHD && from_env == 1);
    assert(fabsf(rsx_metal_resolve_res_scale("3", "hd", &preset, &from_env) - 3.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_4K && from_env == 1);
    assert(fabsf(rsx_metal_resolve_res_scale("1", "4k", &preset, &from_env) - 1.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_HD && from_env == 1);

    // Out-of-range env falls back to persisted preset
    assert(fabsf(rsx_metal_resolve_res_scale("0.5", "4k", &preset, &from_env) - 3.0f) < 1e-5f);
    assert(preset == RSX_RES_PRESET_4K && from_env == 0);
}

static void test_graphics_quality_options(void)
{
    int from_env = -1;

    // Anisotropic filtering: default 8x, saved value, env override, clamping
    assert(rsx_metal_resolve_aniso(NULL, NULL, 8, &from_env) == 8 && from_env == 0);
    assert(rsx_metal_resolve_aniso(NULL, "0", 8, &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_aniso(NULL, "off", 8, &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_aniso(NULL, "4x", 8, &from_env) == 4 && from_env == 0);
    assert(rsx_metal_resolve_aniso(NULL, "32", 8, &from_env) == 16 && from_env == 0);
    assert(rsx_metal_resolve_aniso("16", "4", 8, &from_env) == 16 && from_env == 1);
    assert(rsx_metal_resolve_aniso("0", "16", 8, &from_env) == 0 && from_env == 1);

    // FXAA
    assert(rsx_metal_resolve_fxaa(NULL, NULL, &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_fxaa(NULL, "1", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_fxaa("fxaa", "0", &from_env) == 1 && from_env == 1);
    assert(rsx_metal_resolve_fxaa("off", "1", &from_env) == 0 && from_env == 1);

    // Sharpening (CAS)
    assert(fabsf(rsx_metal_resolve_sharpen(NULL, NULL, &from_env) - 0.0f) < 1e-5f && from_env == 0);
    assert(fabsf(rsx_metal_resolve_sharpen(NULL, "0.15", &from_env) - 0.15f) < 1e-5f && from_env == 0);
    assert(fabsf(rsx_metal_resolve_sharpen(NULL, "2.5", &from_env) - 1.0f) < 1e-5f && from_env == 0);
    assert(fabsf(rsx_metal_resolve_sharpen("0.30", "0", &from_env) - 0.30f) < 1e-5f && from_env == 1);
    assert(fabsf(rsx_metal_resolve_sharpen("0", "0.50", &from_env) - 0.0f) < 1e-5f && from_env == 1);

    // Native 2x MSAA
    assert(rsx_metal_resolve_native_msaa(NULL, NULL, &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_native_msaa(NULL, "0", &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_native_msaa(NULL, "1", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_native_msaa("0", "1", &from_env) == 0 && from_env == 1);
    assert(rsx_metal_resolve_native_msaa("1", "0", &from_env) == 1 && from_env == 1);

    // Frame Rate Cap (#105): 30/60/90/120/144/240, Match Display (VSync), Unlimited
    assert(rsx_metal_resolve_fps_cap(NULL, NULL, &from_env) == RSX_FPS_CAP_60 && from_env == 0);
    assert(rsx_metal_resolve_fps_cap("", "30", &from_env) == RSX_FPS_CAP_30 && from_env == 0);
    assert(rsx_metal_resolve_fps_cap(NULL, "bogus", &from_env) == RSX_FPS_CAP_60 && from_env == 0);
    assert(rsx_metal_parse_fps_cap("30fps") == RSX_FPS_CAP_30);
    assert(rsx_metal_parse_fps_cap("uncapped") == RSX_FPS_CAP_UNLIMITED);
    assert(rsx_metal_parse_fps_cap("0") == RSX_FPS_CAP_UNLIMITED);
    assert(rsx_metal_parse_fps_cap("UNLIMITED") == RSX_FPS_CAP_UNLIMITED);
    assert(rsx_metal_parse_fps_cap("match") == RSX_FPS_CAP_DISPLAY);
    {
        /* Every preset: unique key that round-trips, label, menu slot, Hz = 2x FPS. */
        static const double fps[RSX_FPS_CAP_COUNT] = {
            [RSX_FPS_CAP_30] = 29.97, [RSX_FPS_CAP_60] = 59.94, [RSX_FPS_CAP_90] = 90,
            [RSX_FPS_CAP_120] = 120, [RSX_FPS_CAP_144] = 144, [RSX_FPS_CAP_240] = 240,
            [RSX_FPS_CAP_DISPLAY] = 60, [RSX_FPS_CAP_UNLIMITED] = 500 };
        int in_menu[RSX_FPS_CAP_COUNT] = {0};
        for (int cap = 0; cap < RSX_FPS_CAP_COUNT; cap++) {
            in_menu[rsx_metal_fps_cap_order[cap]]++;
            assert(rsx_metal_parse_fps_cap(rsx_metal_fps_cap_key(cap)) == cap);
            assert(rsx_metal_resolve_fps_cap(NULL, rsx_metal_fps_cap_key(cap), &from_env) == cap && !from_env);
            assert(rsx_metal_fps_cap_label(cap)[0]);
            for (int other = 0; other < cap; other++)
                assert(strcmp(rsx_metal_fps_cap_key(cap), rsx_metal_fps_cap_key(other)));
            const double hz = rsx_metal_fps_cap_hz(cap, 0);
            assert(fabs(hz - 2.0 * fps[cap]) < 1e-9);
            assert(hz >= RSX_VBLANK_HZ_MIN && hz <= RSX_VBLANK_HZ_MAX);
            /* The 500 FPS ceiling is the 2 ms fixed_delta floor. */
            assert(1e6 * 2.0 / hz >= MOTORSTORM_MIN_RAW_RACE_FRAME_US - 1e-6);
        }
        for (int cap = 0; cap < RSX_FPS_CAP_COUNT; cap++) assert(in_menu[cap] == 1);
        assert(rsx_metal_fps_cap_order[RSX_FPS_CAP_COUNT - 1] == RSX_FPS_CAP_UNLIMITED);
        assert(!strcmp(rsx_metal_fps_cap_label(RSX_FPS_CAP_DISPLAY), "Match Display (VSync)"));
        /* Persisted keys written before #105 keep their meaning. */
        assert(!strcmp(rsx_metal_fps_cap_key(RSX_FPS_CAP_30), "30"));
        assert(!strcmp(rsx_metal_fps_cap_key(RSX_FPS_CAP_60), "60"));
        assert(!strcmp(rsx_metal_fps_cap_key(RSX_FPS_CAP_UNLIMITED), "unlimited"));
    }
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_30, 0) - 59.94) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_60, 0) - 119.88) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_UNLIMITED, 0) - 1000.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(-1, 0) - 119.88) < 1e-9);
    // Match Display: native refresh, 60 fallback, clamped to 30..500; fixed caps ignore it.
    assert(rsx_metal_display_fps(0) == 60 && rsx_metal_display_fps(-5) == 60);
    assert(rsx_metal_display_fps(24) == 30 && rsx_metal_display_fps(1000) == 500);
    assert(rsx_metal_display_fps(60) == 60 && rsx_metal_display_fps(120) == 120);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 0) - 120.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 60) - 120.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 120) - 240.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 144) - 288.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 240) - 480.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_DISPLAY, 9999) - 1000.0) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_60, 240) - 119.88) < 1e-9);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_UNLIMITED, 60) - 1000.0) < 1e-9);
    // VSync follows its toggle at every cap; Match Display always syncs.
    for (int cap = 0; cap < RSX_FPS_CAP_COUNT; cap++) {
        assert(rsx_metal_fps_cap_display_sync(cap, 1) == 1);
        assert(rsx_metal_fps_cap_display_sync(cap, 0) == (cap == RSX_FPS_CAP_DISPLAY));
    }
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_120, 0, 120, 1) == 120);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_144, 0, 120, 1) == 120);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_UNLIMITED, 0, 120, 1) == 120);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_90, 0, 120, 1) == 0);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_DISPLAY, 0, 120, 1) == 0);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_120, 1, 120, 1) == 0);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_120, 0, 120, 0) == 0);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_240, 0, 144, 1) == 0);
    assert(rsx_metal_fps_cap_unsynced_display_fps(RSX_FPS_CAP_120, 0, 0, 1) == 0);
    // MOTORSTORM_VBLANK_HZ wins and maps to the nearest fixed preset (never Match Display).
    assert(rsx_metal_resolve_fps_cap("59.94", "unlimited", &from_env) == RSX_FPS_CAP_30 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("119.88", "30", &from_env) == RSX_FPS_CAP_60 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("180", "30", &from_env) == RSX_FPS_CAP_90 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("240", "30", &from_env) == RSX_FPS_CAP_120 && from_env == 1); /* bench.sh */
    assert(rsx_metal_resolve_fps_cap("288", "display", &from_env) == RSX_FPS_CAP_144 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("480", "30", &from_env) == RSX_FPS_CAP_240 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("1000", "30", &from_env) == RSX_FPS_CAP_UNLIMITED && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("30", "90", &from_env) == RSX_FPS_CAP_30 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("1001", "90", &from_env) == RSX_FPS_CAP_90 && from_env == 0);
    assert(rsx_metal_resolve_fps_cap("29", "display", &from_env) == RSX_FPS_CAP_DISPLAY && from_env == 0);
    assert(rsx_metal_resolve_fps_cap("fast", "144", &from_env) == RSX_FPS_CAP_144 && from_env == 0);

    // Ground detail is launch-only, with an explicit override and stock fallback.
    assert(rsx_metal_resolve_detail_distance(NULL, NULL, &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_detail_distance(NULL, "1.5", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_detail_distance("", "1.5", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_detail_distance("1.5", "1", &from_env) == 1 && from_env == 1);
    assert(rsx_metal_resolve_detail_distance("1", "1.5", &from_env) == 0 && from_env == 1);
    assert(rsx_metal_resolve_detail_distance("2", "1.5", &from_env) == 2 && from_env == 1);
    assert(rsx_metal_resolve_detail_distance(NULL, "bogus", NULL) == 0);

    assert(rsx_metal_resolve_detail_distance(NULL, "2.0", &from_env) == 2 && from_env == 0);
    for (int tier = 0; tier <= 2; tier++) {
        assert(rsx_metal_resolve_detail_distance(NULL, rsx_metal_detail_distance_pref(tier), NULL) == tier);
        assert(rsx_metal_detail_distance_scale(tier) == 1.0f + 0.5f * tier);
    }
    assert(!strcmp(rsx_metal_detail_distance_label(2), "Far (2x)"));

    // Shadow Map Scale (default 2 = High 2048)
    assert(rsx_metal_resolve_shadow_scale(NULL, NULL, &from_env) == 2 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale(NULL, "1", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale(NULL, "2", &from_env) == 2 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale(NULL, "4", &from_env) == 4 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale(NULL, "original", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale(NULL, "ultra", &from_env) == 4 && from_env == 0);
    assert(rsx_metal_resolve_shadow_scale("4", "1", &from_env) == 4 && from_env == 1);
    assert(rsx_metal_resolve_shadow_scale("1", "4", &from_env) == 1 && from_env == 1);
    assert(!strcmp(rsx_metal_shadow_scale_label(1), "Original (1024)"));
    assert(!strcmp(rsx_metal_shadow_scale_label(2), "High (2048)"));
    assert(!strcmp(rsx_metal_shadow_scale_label(4), "Ultra (4096)"));
}

static void test_aspect_fit_viewport(void)
{
    // Exact 16:9 -> full drawable, no black bars needed
    RsxAspectViewport vp = rsx_metal_aspect_fit_viewport(1280, 720, 1920, 1080);
    assert(vp.x == 0.0 && vp.y == 0.0 && vp.width == 1920.0 && vp.height == 1080.0 && vp.needs_clear == 0);

    vp = rsx_metal_aspect_fit_viewport(1280, 720, 3840, 2160);
    assert(vp.x == 0.0 && vp.y == 0.0 && vp.width == 3840.0 && vp.height == 2160.0 && vp.needs_clear == 0);

    // 16" MacBook Pro fullscreen (3456x2234, taller than 16:9) -> letterbox
    vp = rsx_metal_aspect_fit_viewport(1280, 720, 3456, 2234);
    assert(vp.needs_clear == 1);
    assert(vp.x == 0.0 && vp.width == 3456.0);
    assert(vp.height == 1944.0);
    assert(vp.y == 145.0);
    assert(fabs((vp.width / vp.height) - (16.0 / 9.0)) < 1e-4);

    // 14" MacBook Pro fullscreen (3024x1964) -> letterbox
    vp = rsx_metal_aspect_fit_viewport(1280, 720, 3024, 1964);
    assert(vp.needs_clear == 1 && vp.x == 0.0 && vp.width == 3024.0 && vp.height == 1701.0);
    assert(vp.y == 131.0);

    // 4:3 (1600x1200) -> letterbox
    vp = rsx_metal_aspect_fit_viewport(1280, 720, 1600, 1200);
    assert(vp.needs_clear == 1 && vp.x == 0.0 && vp.width == 1600.0 && vp.height == 900.0 && vp.y == 150.0);

    // 21:9 ultrawide (3440x1440) -> pillarbox
    vp = rsx_metal_aspect_fit_viewport(1280, 720, 3440, 1440);
    assert(vp.needs_clear == 1 && vp.y == 0.0 && vp.height == 1440.0 && vp.width == 2560.0 && vp.x == 440.0);
}

static void test_startup_window_size(void)
{
    struct { const char* name; double vw, vh; int expect_gt_720p; } cases[] = {
        { "14in MBP",     1512,  944, 1 },
        { "16in MBP",     1728, 1040, 1 },
        { "1080p",        1920, 1020, 1 },
        { "1440p",        2560, 1380, 1 },
        { "Small 1280x800", 1280, 730, 0 },
    };
    const double chrome_w = 0.0, chrome_h = 28.0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        double w = 0, h = 0;
        rsx_metal_startup_content_size(cases[i].vw, cases[i].vh, chrome_w, chrome_h, 16.0, 9.0, &w, &h);
        // Must fit inside visibleFrame including window chrome
        assert(w + chrome_w <= cases[i].vw);
        assert(h + chrome_h <= cases[i].vh);
        // Must preserve 16:9 aspect within 1 pt rounding
        assert(fabs((w / h) - (16.0 / 9.0)) < 0.01);
        if (cases[i].expect_gt_720p) {
            assert(w > 1280.0 && h > 720.0);
        }
        assert(w <= 1920.0 && h <= 1080.0);
    }
}


static int notes;
static void count_note(const char* line) { (void)line; notes++; }

static RsxMetalSettings base_settings(void)
{
    RsxMetalSettings s;
    memset(&s, 0, sizeof s);
    s.res_scale = 2.0f; s.output_scale = 3.0f; s.fps_cap = RSX_FPS_CAP_60;
    s.aniso = 16; s.shadow_scale = 4; s.lod_bias_auto = 1;
    return s;
}

static void test_settings_resolver(void)
{
    const RsxMetalCaps none = {0};
    const RsxMetalCaps all = {.metalfx_spatial = 1, .metalfx_temporal = 1, .frame_interp = 1,
                              .ten_bit = 1, .lod_bias = 1, .temporal_inputs = 1, .hud_split = 1};
    RsxMetalSettings s;

    // Today's options never conflict: nothing changes, nothing is logged.
    s = base_settings(); s.native_msaa = 1; s.fxaa = 1; s.sharpen_milli = 300;
    notes = 0;
    assert(rsx_metal_settings_resolve(&s, &none, count_note) == 0 && notes == 0);
    assert(s.native_msaa == 1 && s.fxaa == 1 && s.lod_bias == 0.0f);

    // Anisotropic filtering clamps to 1-16.
    s = base_settings(); s.aniso = 32;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == RSX_ADJ_ANISO && s.aniso == 16);
    s = base_settings(); s.aniso = 0;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == RSX_ADJ_ANISO && s.aniso == 1);

    // Spatial: unsupported falls back to Off; supported keeps MSAA/FXAA and biases mips.
    s = base_settings(); s.upscaler = RSX_UPSCALER_SPATIAL;
    assert(rsx_metal_settings_resolve(&s, &none, NULL) == RSX_ADJ_UPSCALER);
    assert(s.upscaler == RSX_UPSCALER_OFF && s.lod_bias == 0.0f);
    s = base_settings(); s.upscaler = RSX_UPSCALER_SPATIAL; s.native_msaa = 1; s.fxaa = 1;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == RSX_ADJ_LOD_BIAS);
    assert(s.native_msaa == 1 && s.fxaa == 1);
    assert(fabsf(s.lod_bias - log2f(2.0f / 3.0f)) < 1e-5f);   // 1440p -> 4K: -0.585

    // Temporal without motion vectors: Spatial if supported, else Off.
    RsxMetalCaps no_inputs = all; no_inputs.temporal_inputs = 0;
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL;
    rsx_metal_settings_resolve(&s, &no_inputs, NULL);
    assert(s.upscaler == RSX_UPSCALER_SPATIAL);
    RsxMetalCaps no_metalfx = none;
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL;
    rsx_metal_settings_resolve(&s, &no_metalfx, NULL);
    assert(s.upscaler == RSX_UPSCALER_OFF);

    // A Mac with Spatial but without Temporal keeps the requested render ratio.
    RsxMetalCaps spatial_only = all; spatial_only.metalfx_temporal = 0;
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL; s.native_msaa = 1;
    assert(rsx_metal_settings_resolve(&s, &spatial_only, NULL) ==
           (RSX_ADJ_UPSCALER | RSX_ADJ_LOD_BIAS));
    assert(s.upscaler == RSX_UPSCALER_SPATIAL && s.native_msaa && s.res_scale == 2.0f);

    // Temporal on: MSAA, FXAA and SMAA go off; Spatial keeps them.
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL; s.native_msaa = 1; s.fxaa = 1; s.smaa = 1;
    unsigned changed = rsx_metal_settings_resolve(&s, &all, NULL);
    assert(changed & RSX_ADJ_NATIVE_MSAA && changed & RSX_ADJ_FXAA && changed & RSX_ADJ_SMAA);
    assert(!s.native_msaa && !s.fxaa && !s.smaa && s.upscaler == RSX_UPSCALER_TEMPORAL);

    // FXAA and SMAA are mutually exclusive; SMAA wins.
    s = base_settings(); s.fxaa = 1; s.smaa = 1;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == RSX_ADJ_FXAA && s.smaa && !s.fxaa);

    // Frame interpolation needs support, the HUD split, and a cap above 30.
    s = base_settings(); s.frame_interp = 1;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == 0 && s.frame_interp);
    RsxMetalCaps no_split = all; no_split.hud_split = 0;
    s = base_settings(); s.frame_interp = 1;
    assert(rsx_metal_settings_resolve(&s, &no_split, NULL) == RSX_ADJ_FRAME_INTERP && !s.frame_interp);
    s = base_settings(); s.frame_interp = 1;
    assert(rsx_metal_settings_resolve(&s, &none, NULL) == RSX_ADJ_FRAME_INTERP && !s.frame_interp);
    s = base_settings(); s.frame_interp = 1; s.fps_cap = RSX_FPS_CAP_30;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == RSX_ADJ_FRAME_INTERP && !s.frame_interp);

    // 10-bit falls back to 8-bit when the drawable format is unsupported.
    s = base_settings(); s.ten_bit = 1;
    assert(rsx_metal_settings_resolve(&s, &none, NULL) == RSX_ADJ_TEN_BIT && !s.ten_bit);
    s = base_settings(); s.ten_bit = 1;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == 0 && s.ten_bit);

    // A manual LOD bias is kept; no upscale (render >= output) gives no auto bias.
    s = base_settings(); s.upscaler = RSX_UPSCALER_SPATIAL; s.lod_bias_auto = 0; s.lod_bias = -0.25f;
    rsx_metal_settings_resolve(&s, &all, NULL);
    assert(s.lod_bias == -0.25f);
    s = base_settings(); s.upscaler = RSX_UPSCALER_SPATIAL; s.res_scale = 3.0f;
    assert(rsx_metal_settings_resolve(&s, &all, NULL) == 0 && s.lod_bias == 0.0f);

    // Without descriptor support, the shader can still use manual or auto bias.
    RsxMetalCaps no_bias = all; no_bias.lod_bias = 0;
    s = base_settings(); s.lod_bias_auto = 0; s.lod_bias = -0.5f;
    assert(rsx_metal_settings_resolve(&s, &no_bias, NULL) == 0 && s.lod_bias == -0.5f);
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL;
    assert(rsx_metal_settings_resolve(&s, &no_bias, NULL) == RSX_ADJ_LOD_BIAS);
    assert(fabsf(s.lod_bias - log2f(2.0f / 3.0f)) < 1e-5f);

    RsxTexMipBias bias = rsx_metal_resolve_tex_mip_bias("-0.251", "+0.5", "-1", NULL);
    assert(bias.from_env && !bias.automatic && bias.bias == -0.251f);
    bias = rsx_metal_resolve_tex_mip_bias("auto", "+0.5", "-1", NULL);
    assert(bias.from_env && bias.automatic && bias.bias == 0.0f);
    bias = rsx_metal_resolve_tex_mip_bias("-1e2", NULL, NULL, NULL);
    assert(bias.bias == -1.0f);
    bias = rsx_metal_resolve_tex_mip_bias("+0.5", "-0.5", NULL, NULL);
    assert(bias.from_env && !bias.automatic && bias.bias == 0.0f);
    bias = rsx_metal_resolve_tex_mip_bias("nan", "+0.5", "-1", NULL);
    assert(bias.from_env && !bias.automatic && bias.bias == 0.5f);
    bias = rsx_metal_resolve_tex_mip_bias("inf", "-0.5garbage", "-0.25", NULL);
    assert(!bias.from_env && !bias.automatic && bias.bias == -0.25f);
    bias = rsx_metal_resolve_tex_mip_bias("0x1p0", "1e999", "garbage", NULL);
    assert(!bias.from_env && bias.automatic && bias.bias == 0.0f);

    assert(rsx_metal_qhd_hud_copy_bytes(64, 64, 0) == 192 * 192 * 4);
    assert(rsx_metal_qhd_hud_copy_bytes(512, 512, 0) == 1536 * 1536 * 4);
    assert(rsx_metal_qhd_hud_copy_bytes(512, 256, 1) > 1536 * 768 * 4);
    assert(rsx_metal_qhd_hud_copy_bytes(2048, 2048, 0) == 0);

    // Resolving twice changes nothing more (idempotent).
    s = base_settings(); s.upscaler = RSX_UPSCALER_TEMPORAL; s.native_msaa = 1; s.frame_interp = 1;
    rsx_metal_settings_resolve(&s, &no_inputs, NULL);
    assert(rsx_metal_settings_resolve(&s, &no_inputs, NULL) == 0);
}

static void test_live_view_options(void)
{
    int from_env;
    for (int pct = 0; pct <= 200; pct += 25)
        assert(rsx_metal_resolve_motion_blur(NULL, rsx_metal_motion_blur_pref(pct), NULL) == pct);
    assert(rsx_metal_resolve_motion_blur(NULL, " 25% ", NULL) == 25);
    assert(rsx_metal_resolve_motion_blur(NULL, " OfF ", NULL) == 0);
    assert(rsx_metal_resolve_motion_blur(" DEFAULT ", "75", &from_env) == 100 && from_env == 1);
    assert(rsx_metal_resolve_motion_blur("", "75", &from_env) == 75 && from_env == 0);
    assert(rsx_metal_resolve_motion_blur("12", NULL, NULL) == 0);
    assert(rsx_metal_resolve_motion_blur("13", NULL, NULL) == 25);
    assert(rsx_metal_resolve_motion_blur("201", "0", &from_env) == 100 && from_env == 1);
    assert(rsx_metal_resolve_motion_blur(NULL, "-25", NULL) == 100);
    assert(rsx_metal_resolve_motion_blur(NULL, "50garbage", NULL) == 100);
    assert(rsx_metal_resolve_motion_blur(NULL, NULL, NULL) == 100);

    const int fov_presets[] = {50, 55, 60, 0, 70, 75, 80, 85, 90, 100, 110, 120};
    for (size_t i = 0; i < sizeof fov_presets / sizeof fov_presets[0]; i++) {
        const int deg = fov_presets[i];
        assert(rsx_metal_resolve_fov(NULL, rsx_metal_fov_pref(deg), NULL) == deg);
    }
    assert(rsx_metal_resolve_fov(" 70° ", "90", &from_env) == 70 && from_env == 1);
    assert(rsx_metal_resolve_fov(NULL, "95 DEG ", &from_env) == 95 && from_env == 0);
    assert(rsx_metal_resolve_fov("DEFAULT", "120", &from_env) == 0 && from_env == 1);
    assert(rsx_metal_resolve_fov(NULL, "130", NULL) == 130);
    assert(rsx_metal_resolve_fov(NULL, "131", NULL) == 0);
    assert(rsx_metal_resolve_fov(NULL, "90.5", NULL) == 0);
    assert(rsx_metal_resolve_fov(NULL, "bogus", NULL) == 0);
    const float base = RSX_MOTORSTORM_BASE_HFOV_DEG;
    const float stock = 39.0f;
    const float unchanged = rsx_metal_scale_vfov_deg(stock, 0, base);
    assert(!memcmp(&unchanged, &stock, sizeof stock));
    const float v55 = rsx_metal_scale_vfov_deg(stock, 55, base);
    const float v70 = rsx_metal_scale_vfov_deg(stock, 70, base);
    const float v90 = rsx_metal_scale_vfov_deg(stock, 90, base);
    const float v120 = rsx_metal_scale_vfov_deg(stock, 120, base);
    assert(v55 < stock && stock < v70 && v70 < v90 && v90 < v120);
    const float boost = rsx_metal_scale_vfov_deg(49.0f, 90, base);
    const float half_rad = 3.14159265358979323846f / 360.0f;
    assert(boost > v90);
    assert(fabsf(tanf(boost * half_rad) / tanf(v90 * half_rad) -
                 tanf(49.0f * half_rad) / tanf(stock * half_rad)) < 1e-5f);
    assert(rsx_metal_scale_vfov_deg(139.0f, 120, base) == 140.0f);
    assert(rsx_metal_scale_vfov_deg(0.5f, 50, base) == 2.0f);
    assert(rsx_metal_scale_vfov_deg(stock, 90, INFINITY) == stock);
    assert(isnan(rsx_metal_scale_vfov_deg(NAN, 90, base)));
}

int main(void)
{
    const RsxTemporalJitter jitter = rsx_metal_temporal_jitter(2);
    assert(jitter.x == -0.25f && fabsf(jitter.y - 1.0f / 6.0f) < 1e-6f);
    float offset[2] = {0.0f, 0.0f};
    rsx_metal_temporal_clip_offset(jitter, 1440, 1280, offset);
    assert(fabsf(offset[0] * 720 - jitter.y) < 1e-6f);
    assert(fabsf(-offset[1] * 640 - jitter.x) < 1e-6f);
    test_resolution_presets();
    test_graphics_quality_options();
    test_live_view_options();
    test_aspect_fit_viewport();
    test_startup_window_size();
    test_settings_resolver();
    puts("macos display layout: presets (incl QHD), graphics options, env override, 16:9 letterbox/pillarbox, startup window sizing, and the settings compatibility matrix PASS");
    return 0;
}
