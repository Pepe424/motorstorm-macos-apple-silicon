import sys, collections, pathlib, statistics as st
sys.path.insert(0, 'tools/perf'); import gpu_passes as g
t = pathlib.Path(sys.argv[1]); labels = {}; fr = {}
for c, v in g.rows(g.export(t, 'metal-application-encoders-list')):
    r = dict(zip(c, v)); labels[r['encoder-id'][0]] = r['encoder-label'][1] or r['encoder-label'][0]; fr[r['encoder-id'][0]] = r['frame-number'][0]
tot = collections.Counter(); part = collections.Counter()
for c, v in g.rows(g.export(t, 'metal-gpu-intervals')):
    r = dict(zip(c, v))
    if not (r.get('process', (0, ''))[1] or '').startswith('MotorStorm'): continue
    e = r['encoder-id'][0]; f = fr.get(e); ns = int(r['duration'][0]); tot[f] += ns
    l = labels.get(e, '')
    if l.startswith('pass 3840x2160') or l.startswith('pass 1920x1080'): part[f] += ns
v = sorted(tot.values()); med = st.median(v)
keep = [f for f in tot if tot[f] < 1.4 * med]
rt2=collections.Counter(fr[e] for e in labels if labels[e].startswith('pass 4320x3840 x1 rt2'))
print(f'rt2_enc={st.mean(rt2.values()):.2f} ', end='')
print(f'frames={len(keep)}/{len(tot)} gpu_ms median={st.median([tot[f] for f in keep])/1e6:.2f} mean={st.mean([tot[f] for f in keep])/1e6:.2f} particle_ms={st.mean([part[f] for f in keep])/1e6:.2f}')
