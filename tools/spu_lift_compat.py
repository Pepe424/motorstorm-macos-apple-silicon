"""Map upstream ps3recomp (e85647a3) SPU lifter output back to the pre-upstream
form (749182ee), so hash guards keep auditing the same lifted arithmetic.

Upstream changed SPU output only mechanically: call brackets publish
ctx->drain_ret_pc, tail branches use SPU_DIRECT, and loop heads poll pending
interrupts. old_form() removes exactly those, and drops labels that become
unreferenced; passes still transform the real (new) text."""
import re

_IRQ = (r'        if \(ctx->int_enable && \(ctx->event_status & ctx->event_mask\)\) '
        r'\{ ctx->pc = 0x[0-9A-F]+; g_spu_trampoline_fn = \w+; return; \}\n')


def old_form(text):
    text = re.sub(r'uint32_t _dr = ctx->drain_ret_pc; ctx->drain_ret_pc = 0x[0-9A-F]+; ', '', text)
    text = text.replace('ctx->drain_ret_pc = _dr; ', '')
    text = re.sub(r'SPU_DIRECT\(ctx, (0x[0-9A-F]+), (\w+)\);',
                  r'ctx->pc = \1; g_spu_trampoline_fn = \2; return;', text)
    text = re.sub(_IRQ, '', text)
    used = set(re.findall(r'goto (loc_[0-9A-F]{8});', text))
    return re.sub(r'^(loc_[0-9A-F]{8}):\n',
                  lambda m: m.group(0) if m.group(1) in used else '', text, flags=re.M)
