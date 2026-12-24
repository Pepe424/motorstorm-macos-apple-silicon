#!/bin/sh
# The lifter's guest-memory helpers: same results as before #52 C1/C2, no lost or
# torn vector store under threads, and one page check and one Q access per vector.
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
python3 - "$test_dir" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0, 'vendor/ps3recomp/tools')
from ppu_lifter import HEADER_PREAMBLE
Path(sys.argv[1], 'ppu_recomp.h').write_text(HEADER_PREAMBLE)
PY
common="-std=gnu++20 -Wall -Wextra -fno-strict-aliasing -fwrapv -ffp-contract=off -DPPU_NO_INLINE_LOADS -I$test_dir -Ivendor/ps3recomp/include"
clang++ $common -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
  port/tests/test_ppu_mem_helpers.cpp -o "$test_dir/sanitized"
"$test_dir/sanitized"
clang++ $common -O3 port/tests/test_ppu_mem_helpers.cpp -o "$test_dir/optimized"
"$test_dir/optimized"

if [ "$(uname -m)" = arm64 ]; then
    cat > "$test_dir/leaf.cpp" <<'CPP'
#include "ppu_recomp.h"
extern "C" void leaf_load(ppu_context* c) { vm_raw_ld16(&c->vr[0], c->gpr[3] & ~0xFULL); }
extern "C" void leaf_store(ppu_context* c) { vm_raw_st16(c->gpr[3] & ~0xFULL, &c->vr[0]); }
CPP
    clang++ $common -O3 -mno-outline -S "$test_dir/leaf.cpp" -o "$test_dir/leaf.s"
    python3 - "$test_dir/leaf.s" <<'PY'
import re, sys
asm = open(sys.argv[1]).read()
for name, access in (('load', r'\tldr\tq\d+, \[x\d+, (x|w)\d+'), ('store', r'\tstr\tq\d+, \[x\d+, (x|w)\d+')):
    body = asm[asm.index(f'_leaf_{name}:'):]
    body = body[:body.index('.cfi_endproc')]
    checks = len(re.findall(r'\tldrb\t', body))
    # The flagged store path may be a second copy of the store, never a different one.
    assert checks == 1 and re.search(access, body) and not re.search(r'\tstrb\t', body), body
    print(f'PASS codegen vector {name}: one page check, one Q access')
PY
fi
