// Opt-in macOS passive wait report (#187): PS3_WAIT_LOG=1 in a build configured
// with -DMOTORSTORM_PASSIVE_METRICS=ON prints per role/kind wait totals every
// PS3_WAIT_LOG_SECS (default 5). Compiles to nothing otherwise.
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include "ps3emu/passive_waits.h"
#if PS3_PASSIVE_METRICS && defined(__APPLE__) && !TARGET_OS_IPHONE
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

static const char* const kRole[] = {"main", "ppu", "physics", "ppu_audio", "spurs", "coordinator",
    "spu_audio", "spu_task", "audio_out", "render", "vblank", "callback", "other"};
static const char* const kKind[] = {"job_total", "job_pause", "gpu_read", "flip_api", "sync_mutex"};

static bool wait_report_enabled(const char* v) { return v && !strcmp(v, "1"); }

static int wait_report_secs(const char* s)
{
    if (!s || s[0] < '0' || s[0] > '9') return 5;  // strtol would accept leading space or '+'
    char* end;
    errno = 0;
    const long v = strtol(s, &end, 10);
    return errno == 0 && end != s && !*end && v > 0 && v <= 3600 ? (int)v : 5;
}

// Cumulative baselines instead of ps3_wait_take: a writer adds ns, then count, so a
// reset-style drain between the two would drop that wait's ns. Reading count before ns
// and subtracting last-seen totals keeps every ns; a straddling wait is just reported
// one window later. Only max_ns is reset, and a late max lands in the next window.
struct WaitBase { uint64_t ns, count, reason[4]; };
static WaitBase g_base[PC_COUNT + 1][PW_COUNT];

static ps3_wait_counter wait_report_drain(unsigned r, unsigned k)
{
    ps3_wait_counter* c = &g_ps3_waits[r][k];
    WaitBase& b = g_base[r][k];
    ps3_wait_counter o{};
    const uint64_t n = __atomic_load_n(&c->count, __ATOMIC_ACQUIRE);
    const uint64_t ns = __atomic_load_n(&c->ns, __ATOMIC_ACQUIRE);
    o.count = n - b.count, o.ns = ns - b.ns, b.count = n, b.ns = ns;
    for (unsigned i = 0; i < 4; i++) {
        const uint64_t v = __atomic_load_n(&c->reason[i], __ATOMIC_ACQUIRE);
        o.reason[i] = v - b.reason[i], b.reason[i] = v;
    }
    o.max_ns = __atomic_exchange_n(&c->max_ns, 0, __ATOMIC_RELAXED);
    return o;
}

static std::mutex g_report_mutex;
static std::chrono::steady_clock::time_point g_report_t0;

static bool wait_report_nonzero(const ps3_wait_counter& c)
{
    // Baselines already advanced, so any field left out here would be lost for good.
    return c.count || c.ns || c.max_ns || c.reason[0] || c.reason[1] || c.reason[2] || c.reason[3];
}

static std::atomic<int> g_workers;  // started drainer threads, read by the test

static void wait_report_write(FILE* out)
{
    std::lock_guard<std::mutex> lock(g_report_mutex);
    const auto t1 = std::chrono::steady_clock::now();
    const double dt = std::max(std::chrono::duration<double>(t1 - g_report_t0).count(), 1e-3);
    g_report_t0 = t1;
    for (unsigned r = 0; r <= PC_COUNT; r++)
        for (unsigned k = 0; k < PW_COUNT; k++) {
            const ps3_wait_counter c = wait_report_drain(r, k);
            if (!wait_report_nonzero(c)) continue;
            fprintf(out, "PW role=%s kind=%s n=%llu ms=%.2f ms_per_s=%.2f max_ms=%.3f reason=%llu/%llu/%llu/%llu\n",
                kRole[r], kKind[k], (unsigned long long)c.count, c.ns / 1e6, c.ns / 1e6 / dt,
                c.max_ns / 1e6, (unsigned long long)c.reason[0], (unsigned long long)c.reason[1],
                (unsigned long long)c.reason[2], (unsigned long long)c.reason[3]);
        }
}

// Final drain for atexit and the window-close _exit path; no-op if the reporter never started.
extern "C" void motorstorm_wait_report_flush(void)
{
    if (g_workers) wait_report_write(stderr);
}

extern "C" void motorstorm_wait_report_start(void)
{
    static std::once_flag once;
    if (!wait_report_enabled(getenv("PS3_WAIT_LOG"))) return;
    const int secs = wait_report_secs(getenv("PS3_WAIT_LOG_SECS"));
    std::call_once(once, [secs] {
        ps3_metrics_enable(1);
        g_report_t0 = std::chrono::steady_clock::now();
        g_workers++;
        atexit(motorstorm_wait_report_flush);
        std::thread([secs] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(secs));
                wait_report_write(stderr);
            }
        }).detach();
    });
}
#endif
