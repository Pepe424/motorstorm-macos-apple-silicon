#!/bin/sh
# The lifter's guest-memory helpers (#52 C1/C2): same results as before, also over
# the real loader; the same page-flag samples in the same places, whatever the render
# thread does at any point; no lost or torn vector store under threads; and the
# vector paths compile as intended. Needs no GPU, game files or running game.
# Usage: test_ppu_mem_helpers.sh [vendor directory] (default vendor/ps3recomp)
set -eu
cd "$(dirname "$0")/.."
vendor=${1:-vendor/ps3recomp}
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
python3 - "$vendor/tools" "$test_dir" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0, sys.argv[1])
from ppu_lifter import HEADER_PREAMBLE
Path(sys.argv[2], 'ppu_recomp.h').write_text(HEADER_PREAMBLE)
PY
status=0
# A hang (a leaked push lock) must fail, not block the gate (#298).
run() { perl -e 'alarm shift; exec @ARGV or die "exec: $!"' 300 "$@" || { echo "FAILED: $*" >&2; status=1; }; }
common="-std=gnu++20 -Wall -Wextra -fno-strict-aliasing -fwrapv -ffp-contract=off -DPPU_NO_INLINE_LOADS -I$test_dir -I$vendor/include -I$vendor/runtime/memory"
clang++ $common -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
  port/tests/test_ppu_mem_helpers.cpp -o "$test_dir/sanitized"
run "$test_dir/sanitized"
clang++ $common -O3 port/tests/test_ppu_mem_helpers.cpp -o "$test_dir/optimized"
run "$test_dir/optimized"
clang++ $common -O2 -DTRACE -Wno-unused port/tests/test_ppu_mem_helpers.cpp -o "$test_dir/trace"
run "$test_dir/trace"

clang -O2 -c "$vendor/runtime/memory/guest_read_sync.c" -o "$test_dir/guest_read_sync.o"
clang++ $common -O2 -w -UNDEBUG -ffunction-sections -fdata-sections -Wl,-dead_strip -pthread -Iport/tests \
  -I"$vendor/runtime/ppu" -I"$vendor/runtime/platform" "$vendor/runtime/ppu/ppu_loader.cpp" \
  "$test_dir/guest_read_sync.o" port/tests/test_ppu_mem_loader.cpp -o "$test_dir/loader"
run "$test_dir/loader" 2> "$test_dir/loader.log"
grep -a FAIL "$test_dir/loader.log" >&2 || true   # the rest is the loader reporting the bad accesses

if [ "$(uname -m)" = arm64 ]; then
    cat > "$test_dir/leaf.cpp" <<'CPP'
#include "ppu_recomp.h"
extern "C" void leaf_load(ppu_context* c) { vm_raw_ld16(&c->vr[0], c->gpr[3] & ~0xFULL); }
extern "C" void leaf_store(ppu_context* c) { vm_raw_st16(c->gpr[3] & ~0xFULL, &c->vr[0]); }
extern "C" uint32_t leaf_read32(const ppu_mm* m, uint64_t a) { return vm_read32_mm(m, a); }
extern "C" void leaf_write32(const ppu_mm* m, uint64_t a, uint32_t v) { vm_write32_mm(m, a, v); }
CPP
    clang++ $common -O3 -mno-outline -S "$test_dir/leaf.cpp" -o "$test_dir/leaf.s"
    run python3 - "$test_dir/leaf.s" <<'PY'
import re, sys
asm = open(sys.argv[1]).read()
def body(name):
    text = asm[asm.index(f'\n_{name}:'):]
    return [l.strip().split(';')[0].strip() for l in text[:text.index('.cfi_endproc')].splitlines()[1:] if l.strip()]
def clean_path(lines):
    """The instructions executed when every page flag reads zero."""
    labels = {l[:-1]: i for i, l in enumerate(lines) if l.endswith(':')}
    out, i, known = [], 0, set()   # known: registers holding a flag byte (or a masked one)
    while True:
        l = lines[i]; i += 1
        if l.startswith('.') or l.endswith(':'): continue
        out.append(l)
        op, _, args = l.partition('\t')
        if op == 'ret': return out
        regs = re.split(r',\s*', args)
        if op == 'ldrb': known.add(regs[0])
        elif op in ('orr', 'and') and regs[1] in known: known.add(regs[0])
        elif regs[0] in known and not op.startswith(('tb', 'cb', 'st')): known.discard(regs[0])
        taken = None
        if op in ('cbz', 'tbz', 'cbnz', 'tbnz'):
            assert args.split(',')[0] in known, ('branch on something else', l)
            taken = op in ('cbz', 'tbz')
        elif op == 'b': taken = True
        else: assert not op.startswith('b.') and op != 'cbnz', l
        if taken: i = labels[re.split(r',\s*', args)[-1]]
def guest(path, kind):
    """Bytes of each access through [vm_base + ea]: not the context (x0) and not a flag or a global."""
    base, sizes = set(), []
    for l in path:
        op, _, args = l.partition('\t')
        regs = re.findall(r'\b[xw]\d+\b', args)
        if op == 'add' and re.match(r'x\d+, x\d+, [xw]\d+', args): base.add(regs[0])
        mem = re.search(r'\[(x\d+)(?:, ([^\]]*))?\]', args)
        if not mem or not op.startswith(kind): continue
        indexed = bool(mem[2]) and re.match(r'[xw]\d', mem[2])
        if op == 'ldrb' or not (indexed or mem[1] in base): continue
        size = {'x': 8, 'd': 8, 'q': 16, 'w': 4}[args[0]] if op in (kind + 'r', kind + 'p', kind + 'ur') else 1
        sizes += [size] * (2 if op == kind + 'p' else 1)
    return sizes
for name, kind, cold in (('load', 'ld', ('ld16_dirty', 'ld8_dirty')), ('store', 'st', ('st16_flagged', 'st8_flagged'))):
    lines = body(f'leaf_{name}')
    path = clean_path(lines)
    text = '\n'.join(lines)
    assert guest(path, kind) == [8, 8], (guest(path, kind), text)
    assert guest(path, 'st' if kind == 'ld' else 'ld') == [], text
    assert not any(l.startswith('bl') for l in path), text
    for helper in cold:
        assert len(re.findall(rf'\tb?l?\t?_\w*vm_raw_{helper}', text)) == 1, (helper, text)
    # Two samples right before each half, none dropped or moved over an access.
    order = ''.join('s' if l.startswith('ldrb') else 'A' * (len(guest(path[:i + 1], kind)) - len(guest(path[:i], kind)))
                    for i, l in enumerate(path))
    assert order == 'ssAssA' and text.count('ldrb') == 4, (order, text)
    print(f'PASS codegen vector {name}: {len(path)} instructions on a clean page, two flag samples before each 8-byte access')
for name, samples in (('read32', 2), ('write32', 3)):   # the store also reads the SPU reservation byte
    lines = body(f'leaf_{name}')
    flags = [l for l in lines if l.startswith('ldrb')]
    assert len(flags) == samples, lines
    # C2: both samples read the same page byte (no last-byte address) and unaligned goes out of line.
    assert flags[0].split(',', 1)[1] == flags[1].split(',', 1)[1], flags
    assert sum(l.startswith('b\t') and f'vm_{name}_ua' in l for l in lines) == 1, lines
print('PASS codegen aligned scalar: two samples of one page, unaligned out of line')
PY
fi
exit $status
