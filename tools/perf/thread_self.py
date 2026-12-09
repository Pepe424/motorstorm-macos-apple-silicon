#!/usr/bin/env python3
"""Self samples per function for the sample(1) thread whose stack contains MARKER.
usage: threadself.py SAMPLE.txt MARKER [N]"""
import re,sys,collections
f,marker=sys.argv[1],sys.argv[2]; N=int(sys.argv[3]) if len(sys.argv)>3 else 30
L=open(f).read().split('\n')
s=next(i for i,l in enumerate(L) if l.startswith('Call graph:')); e=next(i for i,l in enumerate(L) if l.startswith('Total number in stack'))
blocks=[];cur=None
for l in L[s+1:e]:
    if re.match(r'^    \d+ Thread_',l): cur=[l]; blocks.append(cur)
    elif cur is not None: cur.append(l)
tb=[b for b in blocks if any(marker in l for l in b)]
for b in tb:
    rows=[]
    for l in b[1:]:
        m=re.match(r'^([\s+!:|]*)(\d+) (.*)$',l)
        if not m: continue
        name=re.sub(r'\s+\(in .*','',m[3]); name=re.sub(r'\s+\+ \d+.*','',name).strip()
        rows.append((len(m[1]),int(m[2]),name))
    selfc=collections.Counter()
    for i,(ind,n,name) in enumerate(rows):
        kids=0;j=i+1
        while j<len(rows) and rows[j][0]>ind:
            if rows[j][0]==rows[i+1][0] if i+1<len(rows) else False: kids+=rows[j][1]
            j+=1
        selfc[name]+=n-kids
    tot=int(re.match(r'^    (\d+)',b[0])[1]); print(b[0].strip()[:60],'total',tot)
    idle=sum(v for k,v in selfc.items() if k.startswith(('__psynch','__semwait','__ulock','semaphore','mach_msg','__workq')))
    print(' idle/wait samples',idle)
    for k,v in selfc.most_common(N): print(f'{v:6d} {100*v/tot:5.1f}%  {k[:100]}')
