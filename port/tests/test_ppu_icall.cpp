#include "ppu_recomp.h"

#include <barrier>
#include <cassert>
#include <thread>

extern "C" void ps3_indirect_call(ppu_context*);
extern "C" void ps3_indirect_call_to(ppu_context*, uint32_t);
extern "C" int* ps3_ppu_dispatch_depth_slot();
extern "C" int* ps3_ppu_vcall_sp_slot();
extern "C" void ppu_register_function(uint64_t, void (*)(ppu_context*));

namespace {

constexpr uint32_t target = 0x10000;

void check_slots(int expected)
{
    assert(*ps3_ppu_dispatch_depth_slot() == expected);
    assert(*ps3_ppu_vcall_sp_slot() == expected);
}

void leaf(ppu_context* ctx)
{
    check_slots(1);
    ctx->gpr[3]++;
}

void replacement(ppu_context* ctx)
{
    check_slots(1);
    ctx->gpr[3] += 2;
}

template<unsigned Delta>
void trampoline(void* arg)
{
    check_slots(1);
    auto* ctx = static_cast<ppu_context*>(arg);
    assert(ctx->trampoline_fn == nullptr);
    ctx->gpr[3] += Delta;
}

void queue_trampoline(ppu_context* ctx)
{
    check_slots(1);
    static std::barrier both_queued(2);
    ctx->trampoline_fn = ctx->thread_id == 1 ? trampoline<10> : trampoline<20>;
    both_queued.arrive_and_wait();
}

void change_nonvolatile(ppu_context* ctx)
{
    leaf(ctx);
    ctx->gpr[14] = 1;
}

} // namespace

int test_ppu_icall(bool diagnostics)
{
    ppu_context ctx{};
    ctx.ctr = target;
    if (diagnostics) {
        ppu_register_function(target, change_nonvolatile);
        ps3_indirect_call(&ctx);
        assert(ctx.gpr[3] == 1 && ctx.gpr[14] == 1);
        check_slots(0);
        return 0;
    }

    ppu_register_function(target, leaf);
    ps3_indirect_call(&ctx);
    assert(ctx.gpr[3] == 1);
    ctx.ctr = target + 4;
    ps3_indirect_call_to(&ctx, target);
    assert(ctx.gpr[3] == 2 && ctx.ctr == target + 4);
    check_slots(0);

    ppu_register_function(target, replacement);
    ps3_indirect_call_to(&ctx, target);
    assert(ctx.gpr[3] == 4);

    ppu_register_function(target, queue_trampoline);
    auto run = [](unsigned thread_id, unsigned expected) {
        ppu_context thread_ctx{};
        thread_ctx.thread_id = thread_id;
        thread_ctx.ctr = target;
        check_slots(0);
        for (unsigned call = 1; call <= 2; ++call) {
            ps3_indirect_call(&thread_ctx);
            assert(thread_ctx.gpr[3] == expected * call);
            assert(thread_ctx.trampoline_fn == nullptr);
            check_slots(0);
        }
    };
    std::thread worker(run, 2, 20);
    run(1, 10);
    worker.join();

    /* Sequential host-thread handoff of the same ppu_context must resolve
     * dispatch TLS on the current host thread, not retain Thread A's TLS. */
    ppu_register_function(target, leaf);
    ppu_context handoff_ctx{};
    handoff_ctx.ctr = target;
    auto run_handoff = [&](uint64_t expected_r3) {
        check_slots(0);
        ps3_indirect_call(&handoff_ctx);
        assert(handoff_ctx.gpr[3] == expected_r3);
        check_slots(0);
    };
    std::thread thread_a(run_handoff, 1);
    thread_a.join();
    std::thread thread_b(run_handoff, 2);
    thread_b.join();
    return 0;
}
