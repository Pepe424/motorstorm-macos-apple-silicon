import sys, collections, pathlib, statistics as st
sys.path.insert(0, 'tools/perf'); import gpu_passes as g
t = pathlib.Path(sys.argv[1]); fr = {}; labels = {}
for c, v in g.rows(g.export(t, 'metal-application-encoders-list')):
    r = dict(zip(c, v)); fr[r['encoder-id'][0]] = int(r['frame-number'][0]); labels[r['encoder-id'][0]] = r['encoder-label'][1] or r['encoder-label'][0]
iv = collections.defaultdict(list)
for c, v in g.rows(g.export(t, 'metal-gpu-intervals')):
    r = dict(zip(c, v))
    if not (r.get('process', (0, ''))[1] or '').startswith('MotorStorm'): continue
    e = r['encoder-id'][0]; s = int(r['start'][0]); iv[fr.get(e)].append((s, s + int(r['duration'][0]), labels.get(e, '')))
fs = sorted(k for k in iv if k is not None)
busy, span, gap, big = [], [], [], collections.Counter()
prev_end = None
for f in fs:
    xs = sorted(iv[f]); u = 0; cs, ce = xs[0][0], xs[0][1]; last = xs[0]
    for s, e, l in xs[1:]:
        if s > ce:
            if s - ce > 300000: big[(last[2][:40], l[:40])] += s - ce
            u += ce - cs; cs, ce = s, e
        else: ce = max(ce, e)
        last = (s, e, l)
    u += ce - cs
    busy.append(u); span.append(xs[-1][1] - xs[0][0])
    if prev_end: gap.append(xs[0][0] - prev_end)
    prev_end = max(e for _, e, _ in xs)
n = len(fs)
print(f'frames={n} busy={st.median(busy)/1e6:.2f} span={st.median(span)/1e6:.2f} interframe_gap={st.median(gap)/1e6:.2f} ms (median)')
print('largest intra-frame idle gaps (>0.3 ms), ms per frame, after -> before:')
for k, v in big.most_common(8): print(f'  {v/n/1e6:5.2f}  {k[0]} -> {k[1]}')
