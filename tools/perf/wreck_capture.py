#!/usr/bin/env python3
"""Capture Bike + The Grizzly through an overboost wreck for B1."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
import pathlib
import re
import signal
import statistics
import subprocess
import threading
import time

from PIL import Image, ImageChops, ImageStat

ROOT = pathlib.Path(__file__).resolve().parents[2]
OCR = ROOT / 'build/ocr_frame'
# Same Bike + The Grizzly menu sequence as run_race.py.
MENU_SCRIPT = (
    '18:0x4000,26:0x4000,35:0x4000,45:0x4000,49:0x4000,'
    '53:0x4000,57:0x20,61:0x20,65:0x4000,80:0x4000,100:0x4000'
)


def read_clock(path):
    label = subprocess.check_output([str(OCR), str(path)], text=True, timeout=10)
    # Match the clock and HUD checks in run_race.py.
    m = re.search(r'\b(\d{2}):([0-5]\d)[.,](\d{2})\b', label)
    clock = int(m[1]) * 60 + int(m[2]) + int(m[3]) / 100.0 if m else None
    return clock, clock is not None and any(w in label.upper() for w in ('BOOST', 'LAP', 'POS'))


def capture_frames(out, frame, frames, stop):
    # Metal truncates and rewrites one PPM. Accept only stable, complete writes.
    seen = None
    while True:
        stopping = stop.is_set()
        try:
            stamp = frame.stat().st_mtime_ns
            if stamp != seen:
                data = frame.read_bytes()
                if frame.stat().st_mtime_ns == stamp:
                    magic, dimensions, maxval, pixels = data.split(b'\n', 3)
                    w, h = map(int, dimensions.split())
                    if magic == b'P6' and maxval == b'255' and w > 0 and h > 0 and len(pixels) == w * h * 3:
                        index = len(frames)
                        name = f'frame-{index:04d}.png'
                        Image.frombytes('RGB', (w, h), pixels).save(out / name, compress_level=1)
                        frames.append({'index': index, 'image': name, 'host_time': stamp / 1e9})
                        seen = stamp
        except (FileNotFoundError, ValueError):
            pass
        if stopping:
            return
        stop.wait(0.008)


def check_running(child, capture):
    if capture.done():
        capture.result()
    if child.poll() is not None:
        raise RuntimeError(f'MotorStorm exited with status {child.returncode}; see native.log')


def wait_for_hud(out, frames, child, capture):
    start = time.monotonic()
    next_ocr = start + 96.0  # Skip the scripted menus, as in the B1 probe.
    checked = None
    while time.monotonic() - start < 210.0:
        check_running(child, capture)
        if frames and frames[-1] is not checked and time.monotonic() >= next_ocr:
            checked = frames[-1]
            clock, has_hud = read_clock(out / checked['image'])
            if has_hud:
                checked['race_clock'] = clock
                return checked['index']
            next_ocr = time.monotonic() + 0.8
        time.sleep(0.05)
    raise RuntimeError('No verified race HUD within 210 seconds; see native.log and captured frames')


def drive(pad, child, capture, boost_secs):
    staging = pad.with_suffix('.next')
    for mask, duration in ((0x0200, 2.0), (0x4200, boost_secs), (0x0000, 6.0)):
        deadline = time.monotonic() + duration
        while time.monotonic() < deadline:
            check_running(child, capture)
            if pad.stat().st_size == 0:
                staging.write_text(f'{mask:#06x} 4 128 128 128 128\n')
                staging.replace(pad)
            time.sleep(0.008)


def stop_game(child):
    if child.poll() is not None:
        return
    try:
        os.killpg(child.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        child.wait(timeout=4)
    except subprocess.TimeoutExpired:
        # Keep the fallback scoped to this launch's process group.
        subprocess.run(['/usr/bin/pkill', '-g', str(child.pid), '-x', 'MotorStormRecomp'],
                       check=False)
        try:
            child.wait(timeout=2)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            child.wait(timeout=4)


def index_frames(out, frames, hud):
    previous = None
    changes = {}
    for frame in frames:
        path = out / frame['image']
        if 'race_clock' not in frame:
            frame['race_clock'], _ = read_clock(path)
        if frame['index'] >= hud:
            with Image.open(path) as png:
                current = png.convert('RGB')
            if previous is not None and previous.size == current.size:
                difference = ImageChops.difference(previous, current)
                changes[frame['index']] = statistics.mean(ImageStat.Stat(difference).mean)
            previous = current

    median = statistics.median(changes.values()) if changes else None
    wreck = {'index': None, 'reason': None}
    for frame in frames[hud + 1:]:
        index = frame['index']
        if frame['race_clock'] is None:
            wreck = {'index': index, 'reason': 'clock_unreadable'}
            break
        if index in changes and changes[index] > 3 * median:
            wreck = {'index': index, 'reason': 'camera_cut'}
            break
    (out / 'index.json').write_text(json.dumps(frames, indent=2) + '\n')
    (out / 'wreck.json').write_text(json.dumps(wreck, indent=2) + '\n')
    return wreck['index']


def positive_number(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError('expected a finite positive number')
    return number


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out', type=pathlib.Path, required=True, help='Fresh output directory')
    p.add_argument('--binary', type=pathlib.Path, default=ROOT / 'build/game/MotorStormRecomp',
                   help='Native game binary (default: build/game/MotorStormRecomp)')
    p.add_argument('--hz', type=positive_number, help='Vblank Hz (default: 119.88 for 60 FPS; 240 for Unlimited)')
    p.add_argument('--res-scale', type=positive_number, default=1.5, help='Render scale (default: 1.5)')
    p.add_argument('--boost-secs', type=positive_number, default=20, help='Seconds holding boost (default: 20)')
    p.add_argument('--every', type=int, default=6, help='Frames between dumps, 1–600 (default: 6)')
    p.add_argument('--extra-env', action='append', default=[], metavar='KEY=VALUE',
                   help='Set an additional launch variable; empty value unsets it')
    window = p.add_mutually_exclusive_group()
    window.add_argument('--window', dest='minimized', action='store_false',
                        help='Show the game window (default)')
    window.add_argument('--minimized', action='store_true', help='Launch the game minimized')
    p.set_defaults(minimized=False)
    args = p.parse_args()
    if not 1 <= args.every <= 600:
        p.error('--every must be between 1 and 600')

    env = dict(os.environ)
    for key in list(env):
        if key.startswith('PS3_FTRACE') or key in (
            'PAD_CLOCK', 'PAD_AUTOPRESS', 'PAD_SWEEP', 'PAD_STICK',
            'MOTORSTORM_JOB_EVENT_WAIT', 'MOTORSTORM_JOB_BOOST', 'PS3_WORKER_QOS_CRITICAL',
        ):
            env.pop(key)
    for kv in args.extra_env:
        key, sep, value = kv.partition('=')
        if not sep or not key or '\0' in kv:
            p.error(f'--extra-env requires KEY=VALUE, got {kv!r}')
        if value:
            env[key] = value
        else:
            env.pop(key, None)
    for key in ('PS3RECOMP_METAL_FRAME_DUMP_AFTER', 'PS3RECOMP_METAL_FRAME_DUMP_PAUSE_DURING_TRACE',
                'PS3RECOMP_METAL_BACKGROUND'):
        env.pop(key, None)

    out = args.out.absolute()
    if out.exists() or out.is_symlink():
        p.error(f'Choose a fresh output directory: {out}')
    if subprocess.run(['/usr/bin/pgrep', '-x', 'MotorStormRecomp'],
                      stdout=subprocess.DEVNULL).returncode != 1:
        p.error('A game is already running or process ownership cannot be checked')
    if not OCR.exists():
        OCR.parent.mkdir(exist_ok=True)
        subprocess.run(['swiftc', '-O', str(ROOT / 'tools/ocr_frame.swift'), '-o', str(OCR)], check=True)
    out.mkdir(parents=True)
    pad, frame, log = (out / name for name in ('pad.txt', 'current.ppm', 'native.log'))
    pad.touch()
    env.update({
        'MOTORSTORM_BIN': str(args.binary.resolve()),
        'MOTORSTORM_LOG': str(log),
        'MOTORSTORM_VBLANK_HZ': str(args.hz if args.hz is not None else 119.88),
        'MOTORSTORM_FRAME_VBLANKS': '2',
        'PAD_FILE': str(pad),
        'PAD_SCRIPT': MENU_SCRIPT,
        'PS3RECOMP_METAL_FRAME_DUMP': str(frame),
        'PS3RECOMP_METAL_FRAME_DUMP_EVERY': str(args.every),
        'PS3RECOMP_METAL_RES_SCALE': str(args.res_scale),
        'PS3RECOMP_METAL_FPS': '1',
        'PS3_MUTE': '1',
    })
    if args.minimized:
        env['PS3RECOMP_METAL_BACKGROUND'] = 'min'

    frames = []
    stop = threading.Event()
    with ThreadPoolExecutor(max_workers=1) as pool:
        child = subprocess.Popen(['sh', str(ROOT / 'tools/play-1080p60.command')],
                                 cwd=ROOT, env=env, stdout=subprocess.DEVNULL, start_new_session=True)
        capture = pool.submit(capture_frames, out, frame, frames, stop)
        try:
            hud = wait_for_hud(out, frames, child, capture)
            drive(pad, child, capture, args.boost_secs)
        finally:
            try:
                stop_game(child)
            finally:
                stop.set()
        capture.result()

    wreck = index_frames(out, frames, hud)
    pattern = re.compile(r'\[RSX FPS\] display=[\d.]+ guest=([\d.]+)')
    with log.open(errors='replace') as stream:
        samples = [float(m[1]) for line in stream if (m := pattern.search(line))]
    fps = f'{statistics.mean(samples):.2f}' if samples else 'none'
    print(f'frames={len(frames)} wreck={wreck if wreck is not None else "none"} guest_fps={fps}')


if __name__ == '__main__':
    main()
