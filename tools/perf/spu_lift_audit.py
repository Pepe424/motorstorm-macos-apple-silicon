#!/usr/bin/env python3
"""Audit: does new (upstream) lifted SPU function equal old one modulo mechanical lifter changes?
usage: spu_audit.py MODULE FUNC_HEX...   (FUNC_HEX like 00008480; 'all' = every function)"""
import re, sys, hashlib
OLD='/tmp/motorstorm-codex-resize/port/spu'; NEW='/tmp/motorstorm-upstream/port/spu'
def norm(s):
    s=re.sub(r'uint32_t _dr = ctx->drain_ret_pc; ctx->drain_ret_pc = 0x[0-9A-F]+; ','',s)
    s=s.replace('ctx->drain_ret_pc = _dr; ','')
    s=re.sub(r'SPU_DIRECT\(ctx, (0x[0-9A-F]+), (\w+)\);',r'ctx->pc = \1; g_spu_trampoline_fn = \2; return;',s)
    return s
def funcs(src):
    out={}
    for m in re.finditer(r'^void (\w+_spu_func_([0-9A-F]{8}))\(spu_context\* ctx\) \{\n', src, re.M):
        end=src.index('\n}\n',m.start())+3; out[m.group(2)]=src[m.start():end]
    return out
mod=sys.argv[1]; want=sys.argv[2:]
o=funcs(open(f'{OLD}/{mod}/spu_recomp.c').read()); n=funcs(open(f'{NEW}/{mod}/spu_recomp.c').read())
if want==['all']: want=sorted(set(o)|set(n))
bad=0
for f in want:
    if f not in o or f not in n: print(f,'MISSING', f in o, f in n); bad+=1; continue
    same=norm(n[f])==o[f]
    if not same:
        bad+=1; print(f,'DIFFERS')
        import difflib; print('\n'.join(list(difflib.unified_diff(o[f].splitlines(),norm(n[f]).splitlines(),lineterm='',n=0))[:12]))
    else: print(f,'ok new_sha',hashlib.sha256(n[f].encode()).hexdigest(),'old_sha',hashlib.sha256(o[f].encode()).hexdigest()[:12])
print('bad',bad,'of',len(want))
