#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../vendor/ps3recomp/libs/video/rsx_metal_display_layout.h"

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
    assert(rsx_metal_resolve_native_msaa(NULL, NULL, &from_env) == 0 && from_env == 0);
    assert(rsx_metal_resolve_native_msaa(NULL, "1", &from_env) == 1 && from_env == 0);
    assert(rsx_metal_resolve_native_msaa("0", "1", &from_env) == 0 && from_env == 1);
    assert(rsx_metal_resolve_native_msaa("1", "0", &from_env) == 1 && from_env == 1);

    // Frame Rate Cap (30 / 60 / Unlimited)
    assert(rsx_metal_resolve_fps_cap(NULL, NULL, &from_env) == RSX_FPS_CAP_60 && from_env == 0);
    assert(rsx_metal_resolve_fps_cap(NULL, "30", &from_env) == RSX_FPS_CAP_30 && from_env == 0);
    assert(rsx_metal_resolve_fps_cap(NULL, "unlimited", &from_env) == RSX_FPS_CAP_UNLIMITED && from_env == 0);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_30) - 59.94) < 1e-3);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_60) - 119.88) < 1e-3);
    assert(fabs(rsx_metal_fps_cap_hz(RSX_FPS_CAP_UNLIMITED) - 240.0) < 1e-3);
    assert(rsx_metal_resolve_fps_cap("59.94", "unlimited", &from_env) == RSX_FPS_CAP_30 && from_env == 1);
    assert(rsx_metal_resolve_fps_cap("240", "30", &from_env) == RSX_FPS_CAP_UNLIMITED && from_env == 1);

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

int main(void)
{
    test_resolution_presets();
    test_graphics_quality_options();
    test_aspect_fit_viewport();
    test_startup_window_size();
    puts("macos display layout: presets (incl QHD), graphics options, env override, 16:9 letterbox/pillarbox, and startup window sizing PASS");
    return 0;
}
