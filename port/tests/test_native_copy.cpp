// Native func_00D18624 copy vs the lifted body (tools/test_native_copy.py),
// linked against the real runtime/memory/guest_read_sync.c.
#include "copy.inc"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

extern "C" { uint8_t* vm_base; }
static unsigned reads;
static void count_read(uint32_t, uint32_t) { ++reads; }
static uint64_t rng = 0x123456789;
static uint64_t next() { rng ^= rng << 13; rng ^= rng >> 7; return rng ^= rng << 17; }
static constexpr unsigned SIZE = 256 * 1024, PAGES = SIZE >> 12;

// Clean GPU state, then optionally mark every test page demand-dirty
// (that arms DIRTY|PUSH, so stores take the push lock too).
static void gpu_state(bool dirty) {
    ps3_gpu_sync_mark(0, SIZE, 0);
    memset(ps3_gpu_dirty_pages, 0, PAGES);
    if (dirty) ps3_gpu_sync_mark(0, SIZE, PS3_GPU_SYNC_DEMAND);
}
static void dirty_words(uint64_t* out) {
    for (unsigned p = 0; p < PAGES; ++p) out[p] = ps3_gpu_sync_dirty_word(p << 12);
}

// A copy onto a push-tracked destination must wait for the push lock.
static bool copy_waits_for_push_lock(std::vector<uint8_t>& mem) {
    gpu_state(false);
    vm_base = mem.data();
    const uint32_t dst = 0x30000, src = 0x10000, n = 4096;
    memset(vm_base + dst, 0xA5, n); memset(vm_base + src, 0x5A, n);
    if (!ps3_gpu_push_track(dst, n, 1) || !(ps3_gpu_dirty_pages[dst >> 12] & PS3_GPU_PUSH_PAGE)) return false;
    ps3_gpu_push_lock();
    std::atomic<int> handled{-1};
    std::thread copier([&] { ppu_context c{}; c.gpr[3] = dst; c.gpr[4] = src; c.gpr[5] = n;
                             handled = ms_native_copy_00D18624(&c); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool blocked = handled == -1 && vm_base[dst] == 0xA5 && vm_base[dst + n - 1] == 0xA5;
    ps3_gpu_push_unlock();
    copier.join();
    ps3_gpu_push_track(dst, n, 0);
    return blocked && handled == 1 && !memcmp(vm_base + dst, vm_base + src, n);
}

static void initial(ppu_context& ctx, unsigned dst, unsigned src, unsigned length) {
    auto* bytes = (uint8_t*)&ctx;
    for (size_t i = 0; i < sizeof ctx; ++i) bytes[i] = (uint8_t)next();
    ctx.gpr[3] = dst; ctx.gpr[4] = src; ctx.gpr[5] = length;
}

// r3 plus everything the PPC64 ABI keeps across a call.
static bool same_abi_state(const ppu_context& a, const ppu_context& b) {
    if (a.gpr[3] != b.gpr[3] || a.gpr[1] != b.gpr[1] || a.gpr[2] != b.gpr[2] || a.lr != b.lr)
        return false;
    for (int r = 13; r < 32; ++r) if (a.gpr[r] != b.gpr[r]) return false;
    if (memcmp(&a.fpr[14], &b.fpr[14], sizeof a.fpr[0] * 18)) return false;
    if (memcmp(&a.vr[20], &b.vr[20], sizeof a.vr[0] * 12)) return false;
    return ((a.cr >> 8) & 0xFFFu) == ((b.cr >> 8) & 0xFFFu);  // CR2-CR4
}

int main() {
    std::vector<uint8_t> a(SIZE), b(SIZE), original(SIZE);
    for (auto& v : original) v = (uint8_t)next();
    ps3_gpu_sync_set_handler(count_read);
    if (!copy_waits_for_push_lock(a)) { fprintf(stderr, "FAIL native copy ignored the push lock\n"); return 1; }
    printf("PASS push-tracked destination: native copy waits for the push lock\n");
    unsigned cases = 0, native = 0;
    for (unsigned sa = 0; sa < 16; ++sa) for (unsigned da = 0; da < 16; ++da)
    for (unsigned length : {0u, 1u, 2u, 7u, 15u, 16u, 17u, 31u, 32u, 33u, 47u, 48u, 127u, 128u, 129u, 1023u, 4096u, 5000u})
    for (unsigned overlap = 0; overlap < 4; ++overlap) {
        const unsigned src = 0x10000 + sa;
        const unsigned dst = overlap == 0 ? 0x18000 + da : overlap == 1 ? 0x10010 + da
                           : overlap == 2 ? 0xffe0 + da : 0x10000 + length + da;  // 3: adjacent
        ppu_context ca{}, cb{}; initial(ca, dst, src, length); cb = ca; a = original; b = original;
        uint64_t lifted_lines[PAGES], candidate_lines[PAGES];
        gpu_state(cases & 1); reads = 0; vm_base = a.data(); reference_copy(&ca);
        const unsigned old_reads = reads; dirty_words(lifted_lines);
        ppu_context probe = cb; vm_base = b.data();
        if (ms_native_copy_00D18624(&probe)) ++native;  // counts the path only; b is reset below
        b = original; gpu_state(cases & 1); reads = 0;
        candidate_copy(&cb); dirty_words(candidate_lines);
        // n == 0: the lift still loads one source block (a read sync) but copies nothing.
        // Invalidation must leave exactly the same dirty lines as the lifted stores.
        const bool same_lines = !memcmp(lifted_lines, candidate_lines, sizeof lifted_lines);
        if (a != b || !same_abi_state(ca, cb) || (length && old_reads && !reads) || !same_lines) {
            fprintf(stderr, "FAIL src=0x%X dst=0x%X n=%u overlap=%u r3 %llx/%llx mem %d reads %u/%u lines %d\n",
                    src, dst, length, overlap, (unsigned long long)ca.gpr[3], (unsigned long long)cb.gpr[3],
                    a != b, old_reads, reads, same_lines);
            return 1;
        }
        ++cases;
    }
    printf("PASS native copy: %u cases (%u on the native path): memory, r3, ABI-preserved registers, GPU hooks\n",
           cases, native);
    gpu_state(false);
    using Clock = std::chrono::steady_clock;
    for (unsigned length : {64u, 256u, 4096u, 65536u}) {
        std::vector<double> times[2]; const unsigned iterations = 20000;
        for (unsigned round = 0; round < 8; ++round) for (unsigned order = 0; order < 2; ++order) {
            const unsigned which = order ^ (round & 1); vm_base = a.data();
            ppu_context c{}; initial(c, 0x20000, 0x1000, length);
            const auto start = Clock::now();
            for (unsigned i = 0; i < iterations; ++i) {
                c.gpr[3] = 0x20000; c.gpr[4] = 0x1000; c.gpr[5] = length;
                if (which) candidate_copy(&c); else reference_copy(&c);
            }
            times[which].push_back(std::chrono::duration<double, std::nano>(Clock::now() - start).count() / iterations);
        }
        for (auto& t : times) std::sort(t.begin(), t.end());
        printf("Host copy %u bytes: lifted %.1f ns, native %.1f ns, %.1fx (kernel only)\n",
               length, times[0][4], times[1][4], times[0][4] / times[1][4]);
    }
}
