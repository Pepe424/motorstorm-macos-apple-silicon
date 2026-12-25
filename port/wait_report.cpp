// Opt-in macOS passive wait report (#187): PS3_WAIT_LOG=1 in a build configured
// with -DMOTORSTORM_PASSIVE_METRICS=ON prints per role/kind wait totals every
// PS3_WAIT_LOG_SECS (default 5). Compiles to nothing otherwise.
#include <TargetConditionals.h>
#include "ps3emu/passive_waits.h"
#if PS3_PASSIVE_METRICS && !TARGET_OS_IPHONE
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

static const char* const kRole[] = {"main", "ppu", "physics", "ppu_audio", "spurs", "coordinator",
    "spu_audio", "spu_task", "audio_out", "render", "vblank", "callback", "other"};
static const char* const kKind[] = {"job_total", "job_pause", "gpu_read", "flip_api", "sync_mutex"};

extern "C" void motorstorm_wait_report_start(void)
{
    const char* on = getenv("PS3_WAIT_LOG");
    if (!on || *on != '1') return;
    ps3_metrics_enable(1);
    const char* s = getenv("PS3_WAIT_LOG_SECS");
    const int secs = s && atoi(s) > 0 ? atoi(s) : 5;
    std::thread([secs] {
        for (auto t0 = std::chrono::steady_clock::now();;) {
            std::this_thread::sleep_for(std::chrono::seconds(secs));
            const auto t1 = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(t1 - t0).count();
            t0 = t1;
            for (unsigned r = 0; r <= PC_COUNT; r++)
                for (unsigned k = 0; k < PW_COUNT; k++) {
                    const ps3_wait_counter c = ps3_wait_take(r, k);
                    if (!c.count) continue;
                    fprintf(stderr, "PW role=%s kind=%s n=%llu ms=%.2f ms_per_s=%.2f max_ms=%.3f reason=%llu/%llu/%llu/%llu\n",
                        kRole[r], kKind[k], (unsigned long long)c.count, c.ns / 1e6, c.ns / 1e6 / dt,
                        c.max_ns / 1e6, (unsigned long long)c.reason[0], (unsigned long long)c.reason[1],
                        (unsigned long long)c.reason[2], (unsigned long long)c.reason[3]);
                }
        }
    }).detach();
}
#endif
