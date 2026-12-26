#include "ppu_recomp.h"
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <unordered_map>
#include <vector>

struct Stop {};
static std::unordered_map<uint32_t, uint8_t> memory;
static std::vector<uint8_t> trace;
static std::set<unsigned> coverage;
static uint64_t rng, seed;
static unsigned mode, steps, calls, returns;
static uint64_t mix(uint64_t x) {
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27; x *= 0x94d049bb133111ebULL; return x ^ (x >> 31);
}
static uint64_t random64() { return rng = mix(rng + 0x9e3779b97f4a7c15ULL); }
static void record(const void* p, size_t n) {
    if (trace.size() + n > 128 * 1024) throw Stop{};
    const auto* b = (const uint8_t*)p; trace.insert(trace.end(), b, b+n);
}
static void event(uint64_t kind, uint64_t a, uint64_t b) {
    uint64_t words[] = {kind, a, b}; record(words, sizeof words);
}
void ms_step(unsigned label) {
    if (++steps > 250) throw Stop{};
    coverage.insert(label); event('L', label, 0);
}
static uint8_t byte(uint32_t a) {
    auto i = memory.find(a);
    if (i != memory.end()) return i->second;
    // Stable byte-addressed memory, ranging from zeroed structs and short
    // counts to arbitrary bit patterns, floats and switch-table targets.
    const uint64_t x = mix((a & ~3u) ^ seed);
    uint32_t v = mode == 0 ? 0 : mode == 1 ? (x & 3) : mode == 2 ? (x & 63) :
                 mode == 3 ? ((x & 0xffff) << 4) : mode == 4 ? (uint32_t)x :
                 mode == 5 ? (0x3f000000u | (x & 0x7fffff)) : 0xffffffffu;
    return (uint8_t)(v >> (8 * (3 - (a & 3))));
}
uint64_t ms_read(unsigned n, uint64_t address) {
    uint64_t v = 0; for (unsigned i=0;i<n;++i) v=(v<<8)|byte((uint32_t)address+i);
    event('R'+n, address, v); return v;
}
void ms_write(unsigned n, uint64_t address, uint64_t value) {
    event('W'+n, address, value);
    for (unsigned i=0;i<n;++i) memory[(uint32_t)address+i]=(uint8_t)(value>>(8*(n-1-i)));
}
void ms_raw_load(void* dst, uint64_t a) {
    uint8_t bytes[16]; for(unsigned i=0;i<16;++i) bytes[i]=byte((uint32_t)a+i);
    event('V',a,16); record(bytes,16); memcpy(dst,bytes,16);
}
void ms_raw_store(uint64_t a, const void* src) {
    event('S',a,16); record(src,16);
    for(unsigned i=0;i<16;++i) memory[(uint32_t)a+i]=((const uint8_t*)src)[i];
}
uint64_t ms_timebase() { uint64_t t=random64(); event('T',t,0); return t; }
static void clobber(ppu_context* c) {
    // Deliberately violate the ABI: opaque hooks and restore routines must
    // not have their nonvolatile results overwritten by cached old values.
    for(unsigned i=0;i<32;++i) {
        c->gpr[i]=random64() & 0xffff;
        const uint64_t bits=random64(); memcpy(&c->fpr[i],&bits,8);
        c->vr[i].d[0]=random64(); c->vr[i].d[1]=random64();
    }
    c->cr=(uint32_t)random64(); c->xer=(uint32_t)random64();
    c->lr=random64(); c->ctr=random64(); c->vscr=(uint32_t)random64();
}
static void tail(void* ptr) {
    auto* c=(ppu_context*)ptr; event('D',0,0); record(c,sizeof *c); clobber(c);
}
void ms_call(ppu_context* c, unsigned tag) {
    ++calls; event('C',tag,0); record(c,sizeof *c); clobber(c);
    if ((rng & 3)==0) c->trampoline_fn=tail;
}
extern "C" void ps3_indirect_call(ppu_context* c) { ms_call(c,0xdead0001); }
extern "C" void ps3_indirect_call_to(ppu_context* c, uint32_t target) { ms_call(c, target); }
extern "C" void ps3_hle_call(unsigned n, ppu_context* c) { ms_call(c,n); }
extern "C" void lv2_syscall(ppu_context* c) { ms_call(c,0xdead0002); }
struct Entry { unsigned address; void (*reference)(ppu_context*); void (*candidate)(ppu_context*); };
#include "entries.inc"

static std::jmp_buf nonlocal_exit;
static void ms_nonlocal_exit(ppu_context* c)
{
    assert(c->gpr[8] == 51 && c->gpr[9] == 52);
    uint64_t bits;
    memcpy(&bits, &c->fpr[0], sizeof bits);
    assert(bits == 0x8000000000000000ULL);
    std::longjmp(nonlocal_exit, 1);
}
static ppu_context* verifier_context;
static uint32_t flip_cr, flip_xer;
static uint64_t ms_verify_timebase()
{
    if (flip_cr || flip_xer) {
        verifier_context->cr ^= flip_cr;
        verifier_context->xer ^= flip_xer;
    } else {
        ++verifier_context->gpr[8];
    }
    return 0;
}

#define ppu_timebase_now ms_verify_timebase
#undef vm_write32
#define vm_write32(a, v) ms_write(4, a, v)
#define DRAIN_TRAMPOLINE(ctx) do { \
    while (g_trampoline_fn) { \
        auto* next = g_trampoline_fn; \
        g_trampoline_fn = nullptr; \
        next(ctx); \
    } \
} while (0)
#include "liveness.inc"
#undef DRAIN_TRAMPOLINE
#undef vm_write32
#undef ppu_timebase_now

struct Result {
    std::vector<uint8_t> events;
    std::unordered_map<uint32_t,uint8_t> bytes;
    ppu_context ctx;
    void (*trampoline)(void*);
    bool complete;
};
static Result run(void(*fn)(ppu_context*), unsigned trial) {
    seed=trial; rng=mix(seed+1); mode=trial%7; steps=0;
    memory.clear(); trace.clear();
    ppu_context c{}; clobber(&c);
    c.gpr[1]=0x800000; c.gpr[2]=0x100000;
    // Keep the memory-copy test bounded, including every alignment.
    c.gpr[3]=0x20000+(trial&15); c.gpr[4]=0x40000+((trial>>4)&15);
    c.gpr[5]=(trial%257)+1; c.gpr[6]=trial;
    bool complete=false;
    try { fn(&c); complete=true; ++returns; } catch(const Stop&) {}
    return {trace,memory,c,c.trampoline_fn,complete};
}
static void check_liveness()
{
    const double nan = std::bit_cast<double>(0x7FF8DEADDEADDEADULL);
    assert(ms_ppu_verify_bits(nan, nan) == 0);
    assert(ms_ppu_verify_bits(0.0, -0.0) != 0);
    assert(ms_ppu_verify_bits(std::numeric_limits<double>::denorm_min(), 0.0) != 0);
    puts("PASS verify bits for NaN payload, signed zero and denormal");

    for (auto entry : { Entry{0xE100, reference_0000E100, live_0000E100},
                        Entry{0xE100, reference_0000E100, verify_0000E100},
                        Entry{0xE120, reference_0000E120, live_0000E120},
                        Entry{0xE120, reference_0000E120, verify_0000E120},
                        Entry{0xE510, reference_0000E510, live_0000E510},
                        Entry{0xE510, reference_0000E510, verify_0000E510} }) {
        Result a = run(entry.reference, 0), b = run(entry.candidate, 0);
        assert(a.complete && b.complete && !a.trampoline && !b.trampoline);
        assert(a.events == b.events && a.bytes == b.bytes);
        assert(memcmp(&a.ctx, &b.ctx, sizeof a.ctx) == 0);
    }

    static ppu_context nonlocal_context;
    for (auto enter : {reference_0000E110, live_0000E110, verify_0000E110}) {
        nonlocal_context = {};
        if (setjmp(nonlocal_exit) == 0) {
            enter(&nonlocal_context);
            assert(false && "Expected nonlocal exit");
        }
    }
    puts("PASS cross-unit chain, split entry, caller continuation, full reload, opaque calls and nonlocal exit");
}

static void check_flags()
{
    for (unsigned trial = 0; trial < 16; ++trial) {
        const uint32_t so = trial & 1;
        const uint32_t ca = (trial >> 1) & 1;
        const uint32_t varargs = (trial >> 2) & 1;
        const uint32_t cr0 = trial & 8 ? 0xF0000000u : 0;
        ppu_context initial{};
        initial.cr = cr0 | 0x050AB009u;
        initial.xer = (so << 31) | ((ca ^ 1) << 29) | 0x4000007Fu;
        initial.fpscr = varargs << 29;
        initial.gpr[3] = ca ? UINT64_MAX : 0;
        initial.gpr[4] = 0x00DEF507u;
        initial.gpr[14] = 0x800000;

        for (auto enter : {reference_0000E600, live_0000E600, verify_0000E600}) {
            ppu_context c = initial;
            memory.clear();
            trace.clear();
            enter(&c);
            const uint32_t packed = ((2u | so) << 28) | (varargs << 25) | 0x00DEF589u;
            assert(c.gpr[5] == packed && ms_read(4, 0x800008) == packed);
            assert(c.gpr[6] == (varargs ? 42u : 0u) && c.gpr[7] == 7u);
            assert(c.gpr[8] == ~initial.gpr[3] + initial.gpr[4] + ca);
            assert(c.gpr[9] == initial.gpr[3] && c.gpr[10] == ca);
            assert(c.cr == ((2u * ca | so) << 28 | (packed & 0x0FFFFFF0u) | 7u));
            assert(c.xer == ((so << 31) | (ca << 29) | 0x4000007Fu));
        }

        initial.gpr[3] = cr0 | 0x500u;
        initial.gpr[4] = ca ? UINT64_MAX : 0;
        for (auto enter : {reference_0000E630, live_0000E630, verify_0000E630}) {
            ppu_context c = initial;
            enter(&c);
            assert(c.gpr[5] == cr0 && c.gpr[6] == ca);
            assert(c.cr == ((initial.cr & 0x0FFFF0FFu) | cr0 | 0x500u));
            assert(c.xer == ((initial.xer & ~0x20000000u) | (ca << 29)));
        }
    }
    puts("PASS packed mfcr save, mtcrf/mfocrf, record/SO, carry, varargs and partial CR merges");
}

int main(int argc, char** argv) {
    if (argc == 2 && strcmp(argv[1], "--wrong-mask") == 0) {
        ppu_context c{};
        wrong_0000E100(&c);
        assert(c.gpr[10] == (42 ^ 0xDEADDEADDEADDEADULL));
        fprintf(stderr, "poison reached r8 at guest PC 0000E300\n");
        ppu_context reference{};
        reference_0000E120(&reference);
        c = {};
        wrong_0000E120(&c);
        assert(reference.fpr[1] == 1.0 && std::isnan(c.fpr[1]));
        assert(reference.gpr[11] == 7 && c.gpr[11] == (reference.gpr[11] ^ 0xDEADDEADDEADDEADULL));
        fprintf(stderr, "poison reached f0 and ctr at guest PC 0000E430\n");
        for (unsigned bit : {0u, 1u}) {
            c = {};
            c.gpr[3] = bit ? 0xF0000000u : 0;
            c.gpr[4] = bit ? UINT64_MAX : 0;
            wrong_0000E630(&c);
            assert(c.gpr[5] == (bit ? 0u : 0xF0000000u) && c.gpr[6] == (bit ^ 1));
        }
        fprintf(stderr, "poison reached CR0 and XER CA in both polarities at guest PC 0000E640\n");
        return 1;
    }
    if (argc == 3) {
        ppu_context c{};
        flip_cr = strcmp(argv[1], "cr0") == 0 ? 0xF0000000u : 0;
        flip_xer = strcmp(argv[1], "xca") == 0 ? 0x20000000u : 0;
        if (strcmp(argv[2], "1") == 0) {
            c.cr = flip_cr;
            c.xer = flip_xer;
        }
        verifier_context = &c;
        verify_0000E650(&c);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--verify-mismatch") == 0) {
        ppu_context c{};
        verifier_context = &c;
        verify_0000E520(&c);
        return 0;
    }
    check_liveness();
    check_flags();
    unsigned trials=0;
    for(const auto& e:entries) {
        unsigned before_calls=calls, before_returns=returns;
        for(unsigned trial=0;trial<512;++trial) {
            Result a=run(e.reference,trial), b=run(e.candidate,trial);
            if(a.events!=b.events || a.bytes!=b.bytes || a.complete!=b.complete ||
               (a.complete && (memcmp(&a.ctx,&b.ctx,sizeof a.ctx) || a.trampoline!=b.trampoline))) {
                size_t first=0; while(first<std::min(a.events.size(),b.events.size()) && a.events[first]==b.events[first]) ++first;
                fprintf(stderr,"FAIL %08x trial=%u events=%zu/%zu first=%zu complete=%d/%d\n",
                        e.address,trial,a.events.size(),b.events.size(),first,a.complete,b.complete);
                return 1;
            }
            ++trials;
        }
        printf("PASS %08x: 512 bounded differential traces; calls=%u returns=%u (both variants)\n",
               e.address,calls-before_calls,returns-before_returns);
    }
    printf("PASS %u traces, %zu guest labels visited; full context at calls/returns, memory operations identical\n",
           trials,coverage.size());
}
