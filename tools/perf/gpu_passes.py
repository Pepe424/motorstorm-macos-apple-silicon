#!/usr/bin/env python3
"""GPU time per render pass from an xctrace Metal System Trace.

Record a race with PS3RECOMP_METAL_LABELS=1 (encoders named by target size,
samples and load/store actions), attach `xcrun xctrace record --template
'Metal System Trace' --attach PID --time-limit 3s --output X.trace`, then:

    python3 tools/perf/gpu_passes.py X.trace [--top 25]
    python3 tools/perf/gpu_passes.py X.trace --sequence   # one frame, in order

Prints, per encoder label and GPU channel (Vertex / Fragment / Compute), the
GPU milliseconds per frame and encoders per frame. Channels overlap in time,
so their sum can exceed the frame time.
"""
import argparse
import collections
import pathlib
import subprocess
import xml.etree.ElementTree as ET


def export(trace, schema):
    out = trace.with_name(f'{trace.stem}.{schema}.xml')
    if not out.exists():
        xpath = f'/trace-toc/run[@number="1"]/data/table[@schema="{schema}"]'
        with open(out, 'wb') as f:
            subprocess.run(['xcrun', 'xctrace', 'export', '--input', str(trace), '--xpath', xpath],
                           stdout=f, check=True)
    return out


def rows(path):
    """Yield (columns, values) per row; values are (text, fmt) with refs resolved."""
    columns, seen = [], {}
    for _, e in ET.iterparse(path, events=('end',)):
        if e.tag == 'mnemonic':
            columns.append(e.text)
        elif e.tag == 'row':
            values = []
            for c in e:
                if 'ref' in c.attrib:
                    values.append(seen[c.attrib['ref']])
                else:
                    values.append((c.text, c.attrib.get('fmt')) if c.tag != 'sentinel' else (None, None))
            yield columns, values
            e.clear()
        if 'id' in e.attrib and e.tag != 'row':
            seen[e.attrib['id']] = (e.text, e.attrib.get('fmt'))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('trace', type=pathlib.Path)
    p.add_argument('--process', default='MotorStormRecomp')
    p.add_argument('--top', type=int, default=25)
    p.add_argument('--sequence', action='store_true',
                   help='encoders of the middle frame in submission order, with GPU us')
    a = p.parse_args()

    labels, order = {}, collections.defaultdict(list)
    for cols, v in rows(export(a.trace, 'metal-application-encoders-list')):
        r = dict(zip(cols, v))
        label = r['encoder-label'][1] or r['encoder-label'][0] or '(unlabeled)'
        labels[r['encoder-id'][0]] = label
        if (r['process'][1] or '').startswith(a.process):
            order[r['frame-number'][0]].append(r['encoder-id'][0])

    time = collections.Counter()
    count = collections.Counter()
    frames = set()
    channel_time = collections.Counter()
    per_encoder = collections.Counter()
    for cols, v in rows(export(a.trace, 'metal-gpu-intervals')):
        r = dict(zip(cols, v))
        process = r.get('process', (None, None))[1] or ''
        if not process.startswith(a.process):
            continue
        channel = r['channel-name'][0]
        label = labels.get(r['encoder-id'][0], '(unknown encoder)')
        ns = int(r['duration'][0])
        time[label, channel] += ns
        count[label, channel] += 1
        channel_time[channel] += ns
        per_encoder[r['encoder-id'][0]] += ns
        frames.add(r['frame-number'][0])

    if a.sequence:
        frame = sorted(order, key=int)[len(order) // 2]
        print(f'frame {frame}: {len(order[frame])} encoders; GPU us (vertex+fragment+compute)')
        for e in order[frame]:
            print(f'{per_encoder[e] / 1e3:8.0f}  {labels[e]}')
        return
    n = max(len(frames), 1)
    print(f'{n} frames; GPU ms/frame by channel: '
          + ', '.join(f'{c} {t / n / 1e6:.2f}' for c, t in channel_time.most_common()))
    print(f'{"ms/frame":>9} {"enc/frame":>9}  channel   label')
    for (label, channel), t in time.most_common(a.top):
        print(f'{t / n / 1e6:9.3f} {count[label, channel] / n:9.1f}  {channel:<9} {label}')


if __name__ == '__main__':
    main()
