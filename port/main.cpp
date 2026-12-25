/*
 * ps3recomp game project -- entry point template.
 *
 * This is the runner. It boots a lifted title through the toolkit's PPU
 * scaffold: allocate the flat guest VM, load the PPU ELF named on the command
 * line, register the lifted function table and the HLE NID handlers, start a
 * frame clock, and dispatch the entry OPD.
 *
 * The scaffold does the work; nothing below reimplements it. ppu_load_elf,
 * ppu_recomp_register, ppu_hle_init, ppu_sysprx_register, ppu_fs_register,
 * lv2_init_syscalls and ppu_run all come from the toolkit, compiled into this
 * project from PS3RECOMP_DIR (see CMakeLists.txt). What is left here is the
 * part a port owns: which backend to present through, how the frame clock is
 * paced, and whatever diagnostics the title turns out to need.
 *
 * runtime/ppu/tests/boot_main.cpp in the toolkit is the same boot in its
 * fully-instrumented form -- crash filter, hang watchdog, guest-PC sampling
 * profiler. Read it when a boot goes wrong; copy from it what the title
 * needs. It is deliberately not what a fresh project starts with.
 *
 * The one part that IS duplicated from it is the frame clock below, because a
 * port is expected to change its pacing and a shared one would be the wrong
 * shape for that. It was copied faithfully, comments and all. If a pacing bug
 * is fixed in one of the two, look at the other.
 *
 * This builds on Windows, macOS and Linux. CI builds and runs it against the
 * boot smoke title on the last two, and compile-checks it against clang-cl on
 * the first (tools/check_ppu_scaffold.py).
 */

/* The lifter's generated header, which declares ppu_context and the function
 * table. It comes first: everything below is written against that struct. */
#include "ppu_recomp.h"

/* The Win32 names -- Sleep, GetTickCount64, CreateThread, InterlockedIncrement,
 * VirtualAlloc, the scalar typedefs -- from one place. On Windows this is a
 * passthrough to <windows.h>; off Windows the toolkit's shim supplies the same
 * names over pthreads and mmap, so the call sites below are written once. */
#include "win32_compat.h"
#include "apple_game_qos.h"
#include "frame_timing.h"
#include "ps3emu/passive_threads.h"

#include <cmath>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <chrono>
#include <thread>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#include <unistd.h>
#if !TARGET_OS_IPHONE
#include <mutex>
#include <unordered_map>
#define MOTORSTORM_PLAYER_OPTIONS_SYNC_RUNTIME 1
#include "player_options_sync.h"
#include "rsx_metal_display_layout.h"
#endif
#endif

/* Developer-only component replay. Normal launches do not call this and
 * do not load fixtures. Keep the CMake option off in ordinary builds. */
#ifdef MOTORSTORM_HAS_JOB_BENCHMARK
extern "C" int motorstorm_job_benchmark_main(int, char**);
#endif
extern "C" int motorstorm_job_benchmark(const char* inputs, const char* report)
{
#ifdef MOTORSTORM_HAS_JOB_BENCHMARK
    char name[] = "job-benchmark";
    char* args[] = {name, const_cast<char*>(inputs), const_cast<char*>(report)};
    return motorstorm_job_benchmark_main(3, args);
#else
    (void)inputs; (void)report;
    return -1;
#endif
}

#ifdef MOTORSTORM_HAS_AUDIO_BENCHMARK
extern "C" int motorstorm_audio_benchmark_main(int, char**);
#endif
extern "C" int motorstorm_audio_benchmark(const char* inputs, const char* report)
{
#ifdef MOTORSTORM_HAS_AUDIO_BENCHMARK
    char name[] = "audio-benchmark";
    char* args[] = {name, const_cast<char*>(inputs), const_cast<char*>(report)};
    return motorstorm_audio_benchmark_main(3, args);
#else
    (void)inputs; (void)report;
    return -1;
#endif
}

#ifdef MOTORSTORM_HAS_VMX_BENCHMARK
extern "C" int motorstorm_vmx_benchmark_main(int, char**);
#endif
extern "C" int motorstorm_vmx_benchmark(const char* report)
{
#ifdef MOTORSTORM_HAS_VMX_BENCHMARK
    char name[] = "vmx-benchmark";
    char* args[] = {name, const_cast<char*>(report)};
    return motorstorm_vmx_benchmark_main(2, args);
#else
    (void)report;
    return -1;
#endif
}

#ifdef _WIN32
/* timeBeginPeriod: <windows.h> arrives with WIN32_LEAN_AND_MEAN set, which
 * excludes the multimedia timer API, so it is asked for by name -- and after
 * windows.h, since timeapi.h uses UINT. No shim exists off Windows because
 * there is nothing to shim: the 15.6 ms default timer granularity this works
 * around is a Windows problem. */
#include <timeapi.h>
#endif

/* ---------------------------------------------------------------------------
 * What the scaffold gives this file
 * -----------------------------------------------------------------------*/
extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT (sys_initialize_tls, ...) */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);

/* This project's own: load whatever real system PRX modules the title needs
 * into guest RAM and register their exports. stubs.cpp has the empty version
 * a game with no lifted PRX wants. */
void     ps3_load_prx_modules(void);
#ifdef MOTORSTORM_HAS_NATIVE_JOBS
void     port_jobmods_register_all(void);
#endif
#ifdef MOTORSTORM_HAS_AUDIO_WORKER
void     port_audio_worker_configure(void);
#endif

extern const char* ppu_vfs_root;              /* host dir the PS3 mount points map into */

/* The status the guest handed to sys_process_exit. A title that exits that way
 * never returns through ppu_run, so this is only read on the path where the
 * entry function unwound instead. */
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

/* Host-provided symbols the runtime and the HLE libraries link against. */
uint8_t* vm_base = nullptr;
extern uint32_t ppu_vm_size;                  /* ppu_loader.cpp: the OOB guard */

/* Guest-callback dispatch. g_ps3_guest_caller is the hook the HLE runtime
 * calls back into recompiled code through -- cellSysutil events and the GCM
 * vblank/flip handlers. ppu_guest_call does the OPD -> dispatch. */
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);
void ppu_gcm_pump(void);
void cellGcm_set_callback_notify(void (*)(void));
uint32_t ppu_allocate_callback_stack(uint32_t);
void ppu_set_callback_stack_top(uint32_t);

/* The GCM half of the frame clock. */
void     motorstorm_gpu_sync_init(void);
void     motorstorm_job_wait_init(void);
void     motorstorm_gpu_sync_service(void);
int      motorstorm_gpu_sync_pending(void);
void     cellGcm_fifo_set_yield_query(int (*query)(void));
void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);      /* drain get -> put */
unsigned cellGcm_flip_request_count(void);
void*    cellGcm_fifo_kick_event(void);
void     cellGcm_fifo_kick_wait(unsigned ms);
}

#if defined(__APPLE__) && !TARGET_OS_IPHONE && defined(MOTORSTORM_MENU_PROBE)
extern "C" const bool motorstorm_menu_probe_enabled = [] {
    const char* value = getenv("MOTORSTORM_MENU_PROBE");
    return value && strcmp(value, "1") == 0;
}();

namespace {
struct MenuProbeStats {
    unsigned long long calls = 0;
    double sum = 0, min = 0, max = 0;
    uint32_t a = 0, b = 0;
};

struct MenuProbeSite {
    uint32_t address;
    MenuProbeStats stats{};
};

constexpr int64_t menu_probe_second = 1000000000;
std::mutex menu_probe_mutex;
MenuProbeSite menu_probe_sites[] = {
    {0x0056C148}, {0x006F5808}, {0x0034087C}, {0x0061144C},
    {0x002EF484}, {0x006118A0}, {0x006E58A4}, {0x0021DB4C},
};

// Called with the mutex held so samples and flip deltas share a window.
int64_t menu_probe_roll_window()
{
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    static int64_t deadline = now + menu_probe_second;
    static unsigned start_flips = cellGcm_flip_request_count();
    static long long elapsed = 0;
    if (now >= deadline) {
        const unsigned flips = cellGcm_flip_request_count();
        const int64_t windows = 1 + (now - deadline) / menu_probe_second;
        for (auto& site : menu_probe_sites) {
            const auto& stats = site.stats;
            if (!stats.calls) continue;
            fprintf(stderr, "[menu probe] t=%lld site=0x%08x calls=%llu flips=%u "
                    "v_sum=%.9g v_min=%.9g v_max=%.9g a=0x%08x b=0x%08x\n",
                    elapsed + 1, site.address, stats.calls, flips - start_flips,
                    stats.sum, stats.min, stats.max, stats.a, stats.b);
            site.stats = {};
        }
        elapsed += windows;
        deadline += windows * menu_probe_second;
        start_flips = flips;
    }
    return deadline;
}
}

extern "C" void motorstorm_menu_probe(uint32_t site, uint32_t a, uint32_t b, double v)
{
    if (!motorstorm_menu_probe_enabled) return;
    const std::lock_guard lock(menu_probe_mutex);
    menu_probe_roll_window();
    for (auto& entry : menu_probe_sites) {
        if (entry.address != site) continue;
        auto& stats = entry.stats;
        stats.min = stats.calls ? std::fmin(stats.min, v) : v;
        stats.max = stats.calls ? std::fmax(stats.max, v) : v;
        ++stats.calls;
        stats.sum += v;
        stats.a = a;
        stats.b = b;
        break;
    }
}
#endif

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
/* D3D12 on Windows, Metal on Apple, and the null backend's headless software
 * path anywhere else -- the same selection runtime/host/host_posix.c and the
 * toolkit's boot harness make. All three expose the same three entry points,
 * so the frame clock below is backend-agnostic. */
#if defined(_WIN32)
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);
#  define rsx_backend_init    rsx_d3d12_backend_init
#  define rsx_backend_present rsx_d3d12_backend_present
#  define rsx_backend_pump    rsx_d3d12_backend_pump_messages
#  define RSX_BACKEND_NAME    "D3D12"
#elif defined(__APPLE__)
extern "C" int  rsx_metal_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_metal_backend_present(void);
extern "C" void rsx_metal_backend_note_guest_frame(void);
extern "C" int  rsx_metal_backend_pump_messages(void);
#if !TARGET_OS_IPHONE
typedef void (*rsx_metal_fps_cap_cb)(int cap_preset, double vblank_hz);
extern "C" void rsx_metal_set_fps_cap_handler(rsx_metal_fps_cap_cb cb);
extern "C" int  rsx_metal_macos_saved_fps_cap(double* out_vblank_hz);
extern "C" float rsx_metal_macos_detail_distance_scale(void);
extern "C" int rsx_metal_macos_fov_deg(void);
#endif
#  define rsx_backend_init    rsx_metal_backend_init
#  define rsx_backend_present rsx_metal_backend_present
#  define rsx_backend_pump    rsx_metal_backend_pump_messages
#  define RSX_BACKEND_NAME    "Metal"
#else
extern "C" int  rsx_null_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_null_backend_present(void);
extern "C" int  rsx_null_backend_pump_messages(void);
#  define rsx_backend_init    rsx_null_backend_init
#  define rsx_backend_present rsx_null_backend_present
#  define rsx_backend_pump    rsx_null_backend_pump_messages
#  define RSX_BACKEND_NAME    "null (headless software)"
#endif

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
/* The flat VM must span every region the PS3 memory map uses, not just the
 * game image: sys_ppu_thread_create puts thread stacks at 0xD0000000, so a
 * smaller arena makes every spawned thread's stack access out of bounds. */
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
/* On real hardware the RSX raises a vblank interrupt about 60 times a second
 * and that is what drives the game's frame loop. With no RSX it is synthesized
 * here: a host thread calls cellGcmTickVBlank/TickFlip, which invoke the
 * handlers the guest registered, and drains the GCM FIFO. Without this the
 * title initialises, registers its handlers and then waits forever.
 *
 * The legacy path catches up elapsed ticks on the rendering thread. The
 * optional independent producer keeps vblank time advancing during a long
 * drain; flip completion and all FIFO/Metal state stay on the render owner. */
static volatile LONG g_frames_presented = 0;
static bool g_independent_vblank = false; /* set before creating any threads */
/* MOTORSTORM_VBLANK_HZ (default 59.94) sets the guest vblank rate. The game
 * caps itself at 30 FPS by counting vblanks. */
static std::atomic<int64_t> vblank_period_ns{16683333};
#if defined(__APPLE__) && !TARGET_OS_IPHONE
static constexpr double kMaxVblankHz = RSX_VBLANK_HZ_MAX; /* Unlimited: 500 FPS */
#else
static constexpr double kMaxVblankHz = 480.0;
#endif
static std::atomic<bool> window_closed{false};

#if TARGET_OS_IPHONE
static std::atomic<bool> ios_active{true};
extern "C" void motorstorm_set_active(int active) {
    ios_active.store(active != 0, std::memory_order_release);
}
#endif

static DWORD WINAPI produce_vblank(LPVOID)
{
    ps3_metrics_thread_role(PC_VBLANK);
    ps3_apple_game_qos("vblank clock", 1);
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    for (;;) {
#if TARGET_OS_IPHONE
        if (!ios_active.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            next = clock::now();
            continue;
        }
#endif
        const auto period = std::chrono::nanoseconds(vblank_period_ns.load(std::memory_order_relaxed));
        std::this_thread::sleep_until(next);
        const auto now = clock::now();
        unsigned fired = 0;
        while (now >= next && fired < 240) {
            /* Only publish a tick: guest code runs through the existing
             * serialized callback pump, never directly on this thread. */
            cellGcmTickVBlank();
            next += period;
            ++fired;
        }
        if (fired == 240 || next < now - std::chrono::milliseconds(100)) next = now + period; /* resume after pause or cap change */
    }
    return 0;
}

static HANDLE g_gcm_callbacks_event;
static uint32_t g_gcm_callbacks_stack;
static void notify_gcm_callbacks(void) { SetEvent(g_gcm_callbacks_event); }
static DWORD WINAPI dispatch_gcm_callbacks(LPVOID)
{
    ps3_metrics_thread_role(PC_CALLBACK);
    ppu_set_callback_stack_top(g_gcm_callbacks_stack);
    for (;;) {
        /* The 1 ms bound also covers a notification claimed while another
         * HLE-boundary pump held the non-reentrant callback guard. */
        WaitForSingleObject(g_gcm_callbacks_event, 1);
        ppu_gcm_pump();
    }
    return 0;
}

/* Frames handed to the backend at a guest FLIP boundary -- one per frame the
 * guest actually finished. The presents made before the guest's first flip, so
 * a fresh window is not left blank through a long boot, carry no guest frame
 * and are deliberately not counted. */
extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

static void present_guest_frame(void)
{
#ifdef __APPLE__
    rsx_metal_backend_note_guest_frame();
#endif
    rsx_backend_present();
    /* This thread increments and guest threads read, so interlocked rather
     * than a volatile ++, which on arm64 is neither atomic nor a fence. */
    InterlockedIncrement(&g_frames_presented);
}

static DWORD WINAPI frame_clock(LPVOID)
{
    ps3_metrics_thread_role(PC_RENDER);
    ps3_apple_game_qos("render", 1);
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "ps3recomp";

    int rsx_ok = (rsx_backend_init(WINDOW_WIDTH, WINDOW_HEIGHT, title) == 0);
    fprintf(stderr, "[rsx] %s backend init %s\n", RSX_BACKEND_NAME,
            rsx_ok ? "OK -- window open" : "FAILED");

    /* Create the wake event on the render owner before publishing its read
     * handler. A guest waiting for a fence or GPU data can then wake us. */
    cellGcm_fifo_kick_event();
    motorstorm_gpu_sync_init();
    if (const char* yield = getenv("MOTORSTORM_GPU_READ_YIELD"); yield && *yield == '1')
        cellGcm_fifo_set_yield_query(motorstorm_gpu_sync_pending);
    if (g_independent_vblank) {
        HANDLE ticker = CreateThread(NULL, 1024 * 1024, produce_vblank, NULL, 0, NULL);
        if (!ticker) {
            fprintf(stderr, "ERROR: independent vblank producer could not start\n");
            exit(1);
        }
        CloseHandle(ticker);
        fprintf(stderr, "[gcm] independent %.2f Hz vblank producer; flip completion remains on render owner\n",
                1e9 / (double)vblank_period_ns.load(std::memory_order_relaxed));
    }
    unsigned  last_flip = 0;
    /* 59.94 Hz, rather than rounding every refresh down to 16 ms (62.5 Hz).
     * Use monotonic sub-millisecond time so game callbacks retain real pacing. */
    const auto tick_now = [] { return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count(); };
    int64_t next_tick = tick_now();
#if defined(__APPLE__) && !TARGET_OS_IPHONE && defined(MOTORSTORM_MENU_PROBE)
    int64_t next_menu_report = next_tick;
#endif

    for (;;) {
#if TARGET_OS_IPHONE
        if (!ios_active.load(std::memory_order_acquire)) {
            Sleep(20);
            next_tick = tick_now();
            continue;
        }
#endif
        motorstorm_gpu_sync_service();
        /* Same idle ceiling as before, but do not sleep through pending work.
         * The upstream boot harness already waits on this event; the project
         * template still used an unconditional sleep. */
        cellGcm_fifo_kick_wait(1);
        int64_t now = tick_now();
#if defined(__APPLE__) && !TARGET_OS_IPHONE && defined(MOTORSTORM_MENU_PROBE)
        // Flush completed windows even after the last instrumented call.
        if (motorstorm_menu_probe_enabled && now >= next_menu_report) {
            const std::lock_guard lock(menu_probe_mutex);
            next_menu_report = menu_probe_roll_window();
        }
#endif
        const int64_t tick_period = vblank_period_ns.load(std::memory_order_relaxed);

        int fired = 0;
        while ((long long)(now - next_tick) >= 0 && fired < 240) {
            if (!g_independent_vblank) cellGcmTickVBlank();
            cellGcmTickFlip();
            /* Present a pending flip BEFORE draining any further. The flip
             * fires at a get==put frame boundary on the guest thread, so the
             * batch held right now is exactly the completed frame; presenting
             * after the drain races the guest's next-frame writes and shows a
             * mixed one. */
            if (rsx_ok && cellGcm_take_flip_pending()) {
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            /* Drain the FIFO every tick. This is what writes the RSX sync-fence
             * labels the game's per-frame logic blocks on, so it has to keep
             * advancing at 60 Hz even while present() throttles. */
            if (rsx_ok) { cellGcm_rsx_process_fifo(); motorstorm_gpu_sync_service(); }
            next_tick += tick_period;
            fired++;
        }
        if (fired >= 240) next_tick = now;   /* fell too far behind -- resync */

        /* Drain at the outer cadence too, not only on the 16 ms tick: titles
         * fence every render pass on a label the drain writes, and one wave of
         * those at 16 ms apiece paces the guest into single-figure frame rates.
         * The real RSX writes them in microseconds. */
        if (rsx_ok) {
            if (cellGcm_take_flip_pending()) {
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            cellGcm_rsx_process_fifo();
            motorstorm_gpu_sync_service();

#if defined(__APPLE__) && !TARGET_OS_IPHONE
            if (window_closed.load(std::memory_order_acquire)) {
                rsx_ok = 0;              /* window closed */
                continue;
            }
#else
            if (rsx_backend_pump() != 0) {
                window_closed.store(true, std::memory_order_release);
                rsx_ok = 0;              /* window closed */
                continue;
            }
#endif
            /* Present on a guest flip. A present on a fixed clock can catch the
             * drain mid-frame and flash a partial one. Before the first flip
             * present freely, so the window is not blank during boot. */
            unsigned fc = cellGcm_flip_request_count();
            if (fc != last_flip) {
                /* This drain reached the marker after the earlier pending
                 * check. Claim it here too; otherwise the next outer pass
                 * presents the very same frame a second time. */
                (void)cellGcm_take_flip_pending();
                present_guest_frame();
                last_flip = fc;
            } else if (fc == 0) {
                rsx_backend_present();
            }
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * VFS root
 * -----------------------------------------------------------------------*/
/* Derive the directory holding PS3_GAME from the EBOOT path
 * <root>/PS3_GAME/USRDIR/EBOOT.elf -> <root>. $PS3_VFS_ROOT overrides. */
static char s_vfs_root[1024];

static void derive_vfs_root(const char* eboot)
{
    const char* env = getenv("PS3_VFS_ROOT");
    if (env && *env) { ppu_vfs_root = env; return; }

    strncpy(s_vfs_root, eboot, sizeof s_vfs_root - 1);
    for (char* p = s_vfs_root; *p; p++) if (*p == '\\') *p = '/';
    /* strip EBOOT.elf, USRDIR and PS3_GAME */
    for (int i = 0; i < 3; i++) { char* s = strrchr(s_vfs_root, '/'); if (s) *s = 0; }
    if (!s_vfs_root[0]) strcpy(s_vfs_root, ".");
    ppu_vfs_root = s_vfs_root;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
#ifdef _WIN32
/* Demand-paging for the flat VM: reserve the whole 4 GB guest space, which
 * costs no commit, and commit each 64 KB page on first access. Every 32-bit
 * guest offset is then valid, so a garbage guest pointer reads zero instead of
 * killing the process. Faults outside the arena fall through untouched. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static bool alloc_guest_vm(void)
{
#ifdef _WIN32
    AddVectoredExceptionHandler(1, vm_commit_veh);
    vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#else
    /* No vectored exception handlers off Windows, so the arena is committed up
     * front and lazily backed by the OS: only pages the title touches cost
     * anything. It stops below the 0xE0000000 mark, so ppu_vm_size arms the
     * loader's bounds check for what is left. */
    vm_base = (uint8_t*)calloc(1, 0xE0000000u);
    ppu_vm_size = 0xE0000000u;
#endif
    return vm_base != nullptr;
}

/* ---------------------------------------------------------------------------
 * Main
 * -----------------------------------------------------------------------*/
/* MOTORSTORM_FRAME_VBLANKS=1: the vblank handler (0x0087EF88) releases a frame
 * once its counter reaches the per-frame interval at *(TOC+0x7F44), 2 = 30 FPS.
 * Setting that interval keeps the guest vblank at its real rate, so anything
 * timed in vblanks keeps real-time speed, unlike raising MOTORSTORM_VBLANK_HZ. */
static std::atomic<uint32_t> frame_vblanks{0};
/* Flip count at the last race-lobby update (motorstorm_frame_ticks), +1; 0 = none yet. */
static std::atomic<unsigned> race_flip{0};
static uint32_t paced_frame_vblanks();

static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    if (frame_vblanks.load(std::memory_order_relaxed) && __builtin_bswap32(*(uint32_t*)(vm_base + opd)) == 0x0087EF88) {
        const uint32_t toc = __builtin_bswap32(*(uint32_t*)(vm_base + opd + 4));
        uint32_t* interval = (uint32_t*)(vm_base + __builtin_bswap32(*(uint32_t*)(vm_base + toc + 0x7F44)));
        *interval = __builtin_bswap32(paced_frame_vblanks());
    }
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

#if defined(__APPLE__) && !TARGET_OS_IPHONE
extern "C" float motorstorm_adjust_fov_deg(float game_vfov_deg)
{
    const int target = rsx_metal_macos_fov_deg();
    const float adjusted = rsx_metal_scale_vfov_deg(game_vfov_deg, target, RSX_MOTORSTORM_BASE_HFOV_DEG);
    static const bool log = [] {
        const char* env = getenv("MOTORSTORM_FOV_LOG");
        return env && strcmp(env, "1") == 0;
    }();
    if (log) {
        using namespace std::chrono;
        static std::atomic<int64_t> next_log_ms{0};
        const int64_t now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
        int64_t next = next_log_ms.load(std::memory_order_relaxed);
        if (now >= next && next_log_ms.compare_exchange_strong(next, now + 1000, std::memory_order_relaxed))
            fprintf(stderr, "[FOV] game_vfov=%.2f -> adjusted=%.2f (target_hfov=%d)\n",
                    game_vfov_deg, adjusted, target);
    }
    return adjusted;
}

extern "C" void motorstorm_scale_detail_distance(uint32_t resource)
{
    const float scale = rsx_metal_macos_detail_distance_scale();
    if (scale == 1.0f) return;

    // GroundRush uses Far to select cells and derives its fade from both fields after loading.
    uint32_t near_bits = vm_read32(resource + 0x4A8);
    uint32_t far_bits = vm_read32(resource + 0x4AC);
    float near_distance, far_distance;
    memcpy(&near_distance, &near_bits, sizeof near_distance);
    memcpy(&far_distance, &far_bits, sizeof far_distance);
    near_distance *= scale;
    far_distance *= scale;
    if (!std::isfinite(near_distance) || !std::isfinite(far_distance) || near_distance >= far_distance)
        return;

    memcpy(&near_bits, &near_distance, sizeof near_bits);
    memcpy(&far_bits, &far_distance, sizeof far_bits);
    vm_write32(resource + 0x4A8, near_bits);
    vm_write32(resource + 0x4AC, far_bits);
}
#endif

/* A fixed-step game timer copies its config's step, 1000000 * vblanks / rate *
 * scale us (config +0x00, +0x18 / +0x10 / +0x14), every frame: 33.3 ms at the
 * original 30 FPS (tools/patch_frame_step.py). With the cap lifted, rescale the
 * copy to the measured flip interval so game speed stays real-time; the scale
 * (slow motion) is kept. */
/* Race frame duration in us, 0 until measured. MOTORSTORM_MAX_RACE_FRAME_US
 * (34000) leaves room for residual EMA jitter around 29.97 FPS. */
static std::atomic<int64_t> frame_real_us{0};

#if defined(__APPLE__) && !TARGET_OS_IPHONE
static std::atomic<uint32_t> timing_epoch{0};

static bool menu_realtime_enabled()
{
    static const bool enabled = [] {
        const char* value = getenv("MOTORSTORM_MENU_REALTIME");
        return !value || atoi(value) != 0;
    }();
    return enabled;
}

static int64_t measured_frame_step_us()
{
    /* The real interval of the current frame, measured flip to flip here: the
     * smoothed race-timer value (frame_real_us) ran menus ~9% slow at 120 FPS. */
    static std::atomic<unsigned> last_flips{0};
    static std::atomic<int64_t> last_ns{0}, frame_us{0};
    const unsigned flips = cellGcm_flip_request_count();
    static std::atomic<uint32_t> seen_epoch{0};
    const uint32_t epoch = timing_epoch.load(std::memory_order_acquire);
    if (seen_epoch.load(std::memory_order_relaxed) != epoch &&
        seen_epoch.exchange(epoch, std::memory_order_relaxed) != epoch) {
        last_flips.store(flips, std::memory_order_relaxed);
        last_ns.store(0, std::memory_order_relaxed);
        frame_us.store(0, std::memory_order_relaxed);
    }
    const unsigned prev = last_flips.exchange(flips, std::memory_order_relaxed);
    if (flips != prev) {
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const int64_t prev_ns = last_ns.exchange(now, std::memory_order_relaxed);
        const int64_t us = prev_ns ? (now - prev_ns) / 1000 / (int64_t)(flips - prev) : 0;
        if (us > 0 && us < 100000) frame_us.store(us, std::memory_order_relaxed);
    }
    return frame_us.load(std::memory_order_relaxed);
}

extern "C" float motorstorm_frame_step_scale(void)
{
    if (!frame_vblanks.load(std::memory_order_relaxed) || !menu_realtime_enabled()) return 1.0f;
    return motorstorm_scale_frame_step(measured_frame_step_us(), 16683, 0.25f);
}

extern "C" float motorstorm_frame_step_scale_30(void)
{
    if (!frame_vblanks.load(std::memory_order_relaxed) || !menu_realtime_enabled()) return 1.0f;
    const int64_t race_us = frame_real_us.load(std::memory_order_relaxed);
    return motorstorm_scale_frame_step(race_us ? race_us : measured_frame_step_us(), 33367, 0.125f);
}

// Per-vehicle boost first-window state for tools/patch_boost_window.py.
static std::mutex boost_window_lock;
static std::unordered_map<uint32_t, motorstorm_boost_window> boost_windows;

extern "C" void motorstorm_boost_window_store(uint32_t vehicle, uint32_t rate_num, uint32_t rate_den)
{
    std::lock_guard<std::mutex> lock(boost_window_lock);
    motorstorm_boost_window_reset(&boost_windows[vehicle], rate_num, rate_den);
}

extern "C" int32_t motorstorm_boost_window_count(uint32_t vehicle, int32_t count, int64_t now_us)
{
    std::lock_guard<std::mutex> lock(boost_window_lock);
    return motorstorm_boost_window_step(&boost_windows[vehicle], count, now_us);
}
#endif

extern "C" void motorstorm_fixed_delta(uint32_t delta, uint32_t config)
{
    static std::atomic<unsigned> last_flips{0};
    static std::atomic<int64_t> last_ns{0}, frame_us{0}, smooth_us{0};
    if (!frame_vblanks.load(std::memory_order_relaxed)) return;
    /* Frames release on an 8.3 ms vblank grid, so the raw interval jumps
     * between 16.7/25/33 ms frame to frame. Feed physics a running average
     * (1/8 per displayed flip, not per timer call: the race calls this twice a
     * frame) instead: same long-run game speed, no per-frame step jitter for
     * controllers tuned to a fixed step (the bike's in-air balance).
     * MOTORSTORM_DT_SMOOTH=0 restores the raw interval. */
    static const bool smooth_on = [] { const char* e = getenv("MOTORSTORM_DT_SMOOTH"); return !e || atoi(e) != 0; }();
    const unsigned flips = cellGcm_flip_request_count();
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    static std::atomic<uint32_t> seen_epoch{0};
    const uint32_t epoch = timing_epoch.load(std::memory_order_acquire);
    if (seen_epoch.load(std::memory_order_relaxed) != epoch &&
        seen_epoch.exchange(epoch, std::memory_order_relaxed) != epoch) {
        last_flips.store(flips, std::memory_order_relaxed);
        last_ns.store(0, std::memory_order_relaxed);
        frame_us.store(0, std::memory_order_relaxed);
        smooth_us.store(0, std::memory_order_relaxed);
        frame_real_us.store(0, std::memory_order_relaxed);
    }
#endif
    const unsigned prev = last_flips.exchange(flips, std::memory_order_relaxed);
    if (flips != prev) {
        const unsigned df = flips - prev;
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const int64_t prev_ns = last_ns.exchange(now, std::memory_order_relaxed);
#if defined(__APPLE__) && !TARGET_OS_IPHONE
        if (prev_ns && motorstorm_should_reset_race_ema(df, now - prev_ns)) {
            frame_us.store(0, std::memory_order_relaxed);
            smooth_us.store(0, std::memory_order_relaxed);
            frame_real_us.store(0, std::memory_order_relaxed);
            return;
        }
#endif
        /* Ignore brief multi-frame gaps so they don't skew frame_us. */
        if (prev_ns && df <= 2) {
            const int64_t us = (now - prev_ns) / 1000 / (int64_t)df;
            /* Bound hitches without clipping the long half of 30 FPS jitter. */
            const int64_t raw_us = motorstorm_bound_raw_race_us(us);
            const int64_t s = smooth_us.load(std::memory_order_relaxed);
            frame_us.store(raw_us, std::memory_order_relaxed);
            smooth_us.store(motorstorm_ema_race_us(s, raw_us), std::memory_order_relaxed);
        }
    }
    const uint32_t vblanks = __builtin_bswap32(*(uint32_t*)(vm_base + config + 0x18));
    const uint32_t rate = __builtin_bswap32(*(uint32_t*)(vm_base + config + 0x10));
    const int64_t measured_us = (smooth_on ? smooth_us : frame_us).load(std::memory_order_relaxed);
    if (!measured_us) return;
    const int64_t real_us = motorstorm_bound_race_frame_us(measured_us);
    frame_real_us.store(real_us, std::memory_order_relaxed);
    if (vblanks - 1 >= 8 || rate - 1 >= 240) return;
    uint64_t* d = (uint64_t*)(vm_base + delta);
    const int64_t step = (int64_t)__builtin_bswap64(*d);
    *d = __builtin_bswap64((uint64_t)(step * real_us * rate / (1000000ll * vblanks)));
}

/* The race lobby counts its pre-race sequence (the 3-2-1 countdown, GO) in
 * 30 FPS frames (func_00412D6C, +1 per update). Advance it once per real
 * 1/30 s instead, never more than once per frame so no count is skipped:
 * below 30 FPS it counts every frame, as the original game does. */
extern "C" uint32_t motorstorm_frame_ticks(void)
{
    race_flip.store(cellGcm_flip_request_count() + 1, std::memory_order_relaxed);
    static std::atomic<int64_t> acc{0};
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    static std::atomic<uint32_t> seen_epoch{0};
    const uint32_t epoch = timing_epoch.load(std::memory_order_acquire);
    if (seen_epoch.load(std::memory_order_relaxed) != epoch &&
        seen_epoch.exchange(epoch, std::memory_order_relaxed) != epoch) {
        acc.store(0, std::memory_order_relaxed);
    }
#endif
    const int64_t tick_us = 1000000 / 30;
    const int64_t real_us = frame_real_us.load(std::memory_order_relaxed);
    if (!frame_vblanks.load(std::memory_order_relaxed) || !real_us) return 1;
    int64_t next = acc.load(std::memory_order_relaxed) + real_us;
    if (next < tick_us) {
        acc.store(next, std::memory_order_relaxed);
        return 0;
    }
    next = next - tick_us < tick_us ? next - tick_us : tick_us;
    acc.store(next, std::memory_order_relaxed);
    return 1;
}

/* macOS scales fixed menu steps to real time, so pacing defaults off.
 * MOTORSTORM_MENU_REALTIME=0 restores the 60 FPS menu pacing default.
 * MOTORSTORM_MENU_PACE overrides either default (1 forces pacing, 0 disables).
 * A lobby update within the last two flips keeps the configured race interval. */
static uint32_t paced_frame_vblanks()
{
    static const bool on = [] {
        const char* value = getenv("MOTORSTORM_MENU_PACE");
        if (value) return atoi(value) != 0;
#if defined(__APPLE__) && !TARGET_OS_IPHONE
        return !menu_realtime_enabled();
#else
        return true;
#endif
    }();
    if (!on) return frame_vblanks.load(std::memory_order_relaxed);
    const uint32_t menu = motorstorm_menu_vblanks(vblank_period_ns.load(std::memory_order_relaxed));
    const uint32_t race_vblanks = frame_vblanks.load(std::memory_order_relaxed);
    if (menu <= race_vblanks) return race_vblanks;
    const unsigned mark = race_flip.load(std::memory_order_relaxed);
    const bool racing = mark && cellGcm_flip_request_count() + 1 - mark <= 2;
    static std::atomic<int> logged{-1};
    if (logged.exchange(racing, std::memory_order_relaxed) != (int)racing)
        fprintf(stderr, "[pace] %s: %u vblanks per frame\n", racing ? "race" : "menu",
                racing ? race_vblanks : menu);
    return racing ? race_vblanks : menu;
}

static uint32_t guest_entry;
static std::atomic<bool> guest_finished{false};
static int guest_result;

#if defined(__APPLE__) && !TARGET_OS_IPHONE
static void apply_macos_fps_cap(int cap_preset, double vblank_hz)
{
    (void)cap_preset;
    if (vblank_hz >= 30.0 && vblank_hz <= kMaxVblankHz) {
        const int64_t period_ns = (int64_t)(1e9 / vblank_hz);
        const int64_t previous_period = vblank_period_ns.exchange(period_ns, std::memory_order_relaxed);
        const bool enable_pacing = !frame_vblanks.load(std::memory_order_relaxed);
        if (enable_pacing) frame_vblanks.store(2, std::memory_order_relaxed);
        if (period_ns != previous_period || enable_pacing) {
            frame_real_us.store(0, std::memory_order_relaxed);
            timing_epoch.fetch_add(1, std::memory_order_release);
        }
    }
}
#endif

static DWORD WINAPI run_guest(LPVOID)
{
    ps3_metrics_thread_role(PC_MAIN);
    ps3_apple_game_qos("main game", 1);
    guest_result = ppu_run(guest_entry, STACK_TOP);
    guest_finished.store(true, std::memory_order_release);
    return 0;
}

#if PS3_PASSIVE_METRICS && defined(__APPLE__) && !TARGET_OS_IPHONE
extern "C" void motorstorm_wait_report_start(void);
extern "C" void motorstorm_wait_report_flush(void);
#endif

extern "C" int motorstorm_main(int argc, char** argv)
{
#if PS3_PASSIVE_METRICS && defined(__APPLE__) && !TARGET_OS_IPHONE
    motorstorm_wait_report_start();
#endif
#if TARGET_OS_IPHONE
    ps3_metrics_thread_role(PC_MAIN);
#endif
    // The iOS offline logger buffers/caps console output off the render/audio
    // threads. Other launchers retain their immediate diagnostic output.
    if (!getenv("MOTORSTORM_BUFFERED_LOG")) {
        setvbuf(stdout, NULL, _IONBF, 0);
        setvbuf(stderr, NULL, _IONBF, 0);
    }
    if (argc < 2) {
        printf("usage: %s <PPU ELF>\n", argv[0]);
        return 2;
    }
#ifdef MOTORSTORM_HAS_NATIVE_JOBS
    // UIKit/AppKit launchers load their environment after static constructors.
    // Register the existing native WWS jobs now, before any guest worker starts.
    // The generated initializer is idempotent for CLI launches that ran it early.
    port_jobmods_register_all();
#endif
#ifdef MOTORSTORM_HAS_AUDIO_WORKER
    port_audio_worker_configure();
#endif
    if (const char* e = getenv("MOTORSTORM_VBLANK_THREAD"); e && !strcmp(e, "1")) {
        const char* counted = getenv("GCM_VBLANK_COUNTED");
        if (!counted || strcmp(counted, "1")) {
            fprintf(stderr, "ERROR: MOTORSTORM_VBLANK_THREAD=1 requires GCM_VBLANK_COUNTED=1\n");
            return 2;
        }
        g_independent_vblank = true;
    }
    if (const char* e = getenv("MOTORSTORM_VBLANK_HZ"); e && atof(e) >= 30.0 && atof(e) <= kMaxVblankHz) {
        vblank_period_ns.store((int64_t)(1e9 / atof(e)), std::memory_order_relaxed);
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    } else {
        double saved_hz = 119.88;
        rsx_metal_macos_saved_fps_cap(&saved_hz);
        vblank_period_ns.store((int64_t)(1e9 / saved_hz), std::memory_order_relaxed);
#endif
    }
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    /* Also with MOTORSTORM_VBLANK_HZ set: at 0, motorstorm_fixed_delta skips the
     * real-time rescale and game speed follows the frame rate. */
    if (!getenv("MOTORSTORM_FRAME_VBLANKS")) frame_vblanks.store(2, std::memory_order_relaxed);
#endif
    if (const char* e = getenv("MOTORSTORM_FRAME_VBLANKS"); e && atoi(e) >= 1)
        frame_vblanks.store((uint32_t)atoi(e), std::memory_order_relaxed);
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    rsx_metal_set_fps_cap_handler(apply_macos_fps_cap);
#endif

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
    /* 1 ms timer resolution. The default granularity is about 15.6 ms, which
     * inflates every shorter wait the title makes and throttles the whole
     * thing. POSIX timers are already fine-grained. */
    timeBeginPeriod(1);
    setvbuf(stdout, NULL, _IONBF, 0);   /* unbuffered: do not lose prints on a kill */
#endif

    printf("=== ps3recomp game runner ===\n");

    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }

    uint32_t entry = ppu_load_elf(argv[1]);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n", argv[1]);
        return 1;
    }

    derive_vfs_root(argv[1]);
    printf("[boot] VFS root: %s\n", ppu_vfs_root);

    ppu_recomp_register();   /* lifted function table -> address map */
    ps3_load_prx_modules();  /* this game's lifted system PRX, if it has any */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    lv2_init_syscalls();     /* the lv2 syscall table */
    motorstorm_job_wait_init();

    /* Install the guest-callback hook, then start the frame clock. It no-ops
     * until the title registers its vblank and flip handlers during init. */
    g_ps3_guest_caller = harness_guest_caller;
    if (const char* e = getenv("MOTORSTORM_GCM_CALLBACK_THREAD"); e && atoi(e)) {
        g_gcm_callbacks_stack = ppu_allocate_callback_stack(1u << 20);
        g_gcm_callbacks_event = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (!g_gcm_callbacks_stack || !g_gcm_callbacks_event ||
            !CreateThread(NULL, 4u * 1024 * 1024, dispatch_gcm_callbacks, NULL, 0, NULL)) {
            fprintf(stderr, "ERROR: GCM callback dispatcher could not start\n"); return 1;
        }
        cellGcm_set_callback_notify(notify_gcm_callbacks);
        fprintf(stderr, "[gcm] dedicated callback dispatcher, private guest stack 0x%08X\n", g_gcm_callbacks_stack);
    }
    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n",
           entry, STACK_TOP);

    int rc;
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    // Cocoa window creation and event pumping dispatch synchronously to the
    // main queue. Keep it serviced while the guest executes on its own stack.
    guest_entry = entry;
    HANDLE guest = CreateThread(NULL, 16u * 1024 * 1024, run_guest, NULL, 0, NULL);
    if (!guest) {
        fprintf(stderr, "ERROR: could not start guest thread\n");
        return 1;
    }
    while (!guest_finished.load(std::memory_order_acquire) &&
           !window_closed.load(std::memory_order_acquire)) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.004, true);
        if (rsx_backend_pump() != 0)
            window_closed.store(true, std::memory_order_release);
        motorstorm_sync_player_options(false);
    }
    if (window_closed.load(std::memory_order_acquire)) {
        motorstorm_sync_player_options(true);
        fprintf(stderr, "[boot] window closed -- exiting\n");
#if PS3_PASSIVE_METRICS && defined(__APPLE__) && !TARGET_OS_IPHONE
        motorstorm_wait_report_flush();
#endif
        fflush(stdout);
        fflush(stderr);
        _exit(0);
    }
    motorstorm_sync_player_options(true);
    rc = guest_result;
#else
    // The iOS host already calls this entry on a dedicated native thread while
    // UIApplicationMain services UIKit/Metal callbacks on the main thread.
    // Match the scheduling policy of the macOS run_guest entry above.
    ps3_apple_game_qos("main game", 1);
    rc = ppu_run(entry, STACK_TOP);
#endif
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);

    /* A title that called sys_process_exit never reaches this line: that path
     * ends in the host exit(). Getting here means the entry function returned
     * instead, so hand back the status the guest published if it published
     * one. Returning a hardcoded 0 would report success for a run that never
     * got anywhere. */
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
