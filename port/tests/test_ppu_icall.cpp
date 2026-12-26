#include "ppu_recomp.h"

#include <barrier>
#include <cassert>
#include <thread>

extern "C" void ps3_indirect_call(ppu_context*);
extern "C" void ps3_indirect_call_to(ppu_context*, uint32_t);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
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
    assert(g_trampoline_fn == nullptr);
    static_cast<ppu_context*>(arg)->gpr[3] += Delta;
}

void queue_trampoline(ppu_context* ctx)
{
    check_slots(1);
    static std::barrier both_queued(2);
    g_trampoline_fn = ctx->thread_id == 1 ? trampoline<10> : trampoline<20>;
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
            assert(g_trampoline_fn == nullptr);
            check_slots(0);
        }
    };
    std::thread worker(run, 2, 20);
    run(1, 10);
    worker.join();
    return 0;
}
