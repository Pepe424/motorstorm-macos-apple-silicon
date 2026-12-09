import collections
import sys
T=sys.argv[1]
names={};flips=[];spans=[]
KIND={30:'shader_build',31:'pipeline_build',35:'shader_translate',36:'shader_metal',12:'gpu_wait',13:'readback',20:'job_wait',25:'gpuread',1:'syscall',2:'usleep',7:'fifo_drain',5:'rsx_sema',6:'rsx_sema_gaveup',11:'gpu_encode',14:'gpu_exec'}
for l in open(T):
    p=l.split()
    if p[0]=='T': names[p[1]]=' '.join(p[2:]); continue
    if p[0].startswith('#') or len(p)<6: continue
    k=int(p[0]); t0=float(p[4]); t1=float(p[5])
    if k==9: flips.append(t0); continue
    if k not in KIND: continue
    if k in (1,2) and names.get(p[1])!='main': continue
    spans.append((t0,t1,KIND[k],p[2],p[3]))
flips.sort()
iv=[(b-a,a,b) for a,b in zip(flips,flips[1:])]
print('frames',len(iv),'median %.1f'%(sorted(x[0] for x in iv)[len(iv)//2]/1000))
long=[x for x in iv if x[0]>24000]
print('frames >24ms:',len(long))
agg=collections.Counter()
for d,a,b in long:
    hit=[s for s in spans if s[0]<b and s[1]>a and min(b,s[1])-max(a,s[0])>1500]
    best=sorted(hit,key=lambda s:-(min(b,s[1])-max(a,s[0])))[:4]
    print(f'{d/1000:5.1f} ms: '+'; '.join(f"{s[2]}({s[3]},{s[4]}) {(min(b,s[1])-max(a,s[0]))/1000:.1f}" for s in best))
    if best: agg[best[0][2]+('/'+best[0][4] if best[0][2]=='syscall' else '')]+=1
print('top blocker per long frame:',agg.most_common())