#!/usr/bin/env python3
"""Race benchmark: boots MotorStorm via tools/play-1080p60.command, picks Bike + The Grizzly
(virtual pad), verifies the race HUD by OCR, then averages [RSX FPS] lines over --duration s."""
import argparse
import json
import os
import pathlib
import re
import shutil
import signal
import statistics
import subprocess
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
# OCR of the race HUD (Vision framework); built from ocr_frame.swift on first use.
OCR = ROOT / 'build/ocr_frame'
# Caller settings must not leak into A/B runs: an exported MOTORSTORM_BIN would
# run that binary for both sides, RSX_/SPU_/SPURS_/CELL_/MOTORSTORM_ values would
# override the launcher defaults, and PAD_ values (stop file, autopress) would
# break the menu script. Pass intended settings with --extra-env.
DROP_PREFIXES = ('RSX_', 'SPURS_', 'SPU_', 'CELL_', 'MOTORSTORM_', 'PAD_', 'PS3_FTRACE')
# Prefixes recorded in config.json (#188: CELL_SYNC_MUTEX_* must show which arm ran).
CONFIG_PREFIXES = ('MOTORSTORM_', 'RSX_', 'GCM_', 'PS3_', 'PS3RECOMP_', 'SPU_', 'SPURS_', 'CELL_',
                   'PAD_', 'MTL_')
# PS3_GAMEDATA_ROOT is dropped too: only --extra-env may pick the save root (#172).
DROP_KEYS = ('PS3_WORKER_QOS_CRITICAL', 'PS3_GAMEDATA_ROOT',
             'PS3RECOMP_METAL_FRAME_DUMP_EVERY', 'PS3RECOMP_METAL_FRAME_DUMP_PAUSE_DURING_TRACE')

# Menu script selects Bike + The Grizzly.
MENU_SCRIPT = (
    '18:0x4000,26:0x4000,35:0x4000,45:0x4000,49:0x4000,'
    '53:0x4000,57:0x20,61:0x20,65:0x4000,80:0x4000'
)


def extract_clock(ocr_text):
    # OCR confusions seen in race HUD frames (#119, #478, #481): O/Q for 0, '.' for ':' between
    # minutes and seconds, and ':' or '„' for the decimal point. Reject adjacent word/dot/colon
    # chars so embedded dotted or chained numeric tokens cannot match (#479).
    m = re.search(r'(?<![\w.:])([\dOoQq]{2})[:.]([\dOoQq]{2})[.,:„](\d{2})(?![\w.:])', ocr_text)
    if not m:
        return None
    minutes, seconds = (int(g.translate(str.maketrans('OoQq', '0000'))) for g in (m[1], m[2]))
    return None if seconds > 59 else minutes * 60 + seconds + int(m[3]) / 100.0


# With the repo save, 80:0x4000 enters the race and the clock starts at ~83.3 s.
# The 100:0x4000 press was removed because it applied boost during the race (#217).
# A missed press delays the start and shifts the timed window to another part of the track (#166).
# Saves that reach the countdown later need --max-race-start (#184).
MAX_RACE_START_S = 86.0


# Staged A/B copies run as MotorStormRecomp-<variant>; pgrep -x MotorStormRecomp misses them (#210).
GAME_NAME = re.compile(r'MotorStormRecomp(-[^/]*)?')


def running_games(ps_out):
    """(pid, path) of game processes in `ps -axo pid=,comm=` output, staged variants included."""
    games = []
    for line in ps_out.splitlines():
        pid, _, comm = line.strip().partition(' ')
        comm = comm.strip()
        if GAME_NAME.fullmatch(os.path.basename(comm)):
            games.append((int(pid), comm))
    return games


def require_no_game():
    """Refuse to launch while any game runs, ours or the user's (CLAUDE.md §5)."""
    ps = subprocess.run(['/bin/ps', '-axo', 'pid=,comm='], capture_output=True, text=True)
    if ps.returncode != 0:
        raise SystemExit(f'Cannot list processes to check for a running game (ps rc={ps.returncode})')
    games = running_games(ps.stdout)
    if games:
        raise SystemExit(f'A game is already running: {games}')


FPS_LINE = re.compile(
    r'\[RSX FPS\] display=([\d.]+) guest=([\d.]+) avg_ms=([\d.]+) p95_ms=([\d.]+) max_ms=([\d.]+)'
    r'(?: age_s=[\d.]+ guest_avg_ms=([\d.]+) guest_p95_ms=([\d.]+) guest_max_ms=([\d.]+))?')


def window_samples(window_text, duration):
    """[RSX FPS] rows of the timed window without its partial first and last 1 s buckets. Raise when
    fewer than duration - 3 rows remain: the log was cut short or the timer stalled. Older binaries
    print no guest_* fields; those rows carry None there."""
    rows = [tuple(None if v == '' else float(v) for v in m) for m in FPS_LINE.findall(window_text)][1:-1]
    need = max(1, int(duration) - 3)
    if len(rows) < need:
        raise RuntimeError(f'Incomplete sample window: {len(rows)} [RSX FPS] rows, need {need} for '
                           f'--duration {duration:g}')
    return rows


def check_window(rc, elapsed, duration):
    """Fail closed when the game exited (any code) or the window ran short of --duration."""
    if rc is not None:
        raise RuntimeError(f'Game exited with code {rc} after {elapsed:.1f} s of the {duration:g} s window')
    if elapsed < duration:
        raise RuntimeError(f'Timed window ran {elapsed:.1f} s of {duration:g} s')


def clock_wait(race_t, target):
    """Seconds from the screenshot until the race clock reads target (#184)."""
    if race_t > target:
        raise RuntimeError(f'Race clock {race_t:.2f} s already past --window-at-clock {target:g}')
    return target - race_t


def verify_hud(label, start_after, max_race_start):
    """Return (race clock, race start s after launch) or raise why the frame is not the bench scene."""
    race_t = extract_clock(label)
    upper = label.upper()
    if 'WRONG WAY' in upper:
        raise RuntimeError(f'Car faces the wrong way (race clock {race_t}); late race start? OCR: {label!r}')
    if race_t is None or not any(w in upper for w in ('BOOST', 'LAP', 'POS')):
        raise RuntimeError(f'Screenshot does not verify active racing HUD: {label!r}')
    start = start_after - race_t
    if start > max_race_start:
        raise RuntimeError(f'Race started {start:.1f} s after launch, {start - max_race_start:.1f} s past '
                           f'--max-race-start {max_race_start:g} (clock {race_t:.2f} s at {start_after:g} s): '
                           'menu script lost sync')
    return race_t, start


def child_env(base, fixed, extra_env):
    """Clean caller env, then the fixed benchmark set, then --extra-env (empty value unsets)."""
    env = {k: v for k, v in base.items() if k not in DROP_KEYS and not k.startswith(DROP_PREFIXES)}
    env.update(fixed)
    for kv in extra_env:
        k, sep, v = kv.partition('=')
        if not sep or not k or '\0' in kv:
            raise SystemExit(f'--extra-env requires KEY=VALUE, got {kv!r}')
        if v == '':
            env.pop(k, None)
        else:
            env[k] = v
    return env


def race_config(env):
    """The launch settings recorded in config.json."""
    return {k: v for k, v in sorted(env.items()) if k.startswith(CONFIG_PREFIXES)}


def isolate_gamedata(out, env):
    """Point PS3_GAMEDATA_ROOT at a fresh copy of ROOT/gamedata in out, so runs start from the same
    save and never write the user's real saves (#172). An explicit value in env is kept unless it is
    the real ./gamedata."""
    seed = ROOT / 'gamedata'
    if 'PS3_GAMEDATA_ROOT' in env:
        if (ROOT / env['PS3_GAMEDATA_ROOT']).resolve() == seed.resolve():
            raise SystemExit(f'PS3_GAMEDATA_ROOT must not be the real {seed}; pass a copy')
        return
    copy = out / 'gamedata'
    if seed.is_dir():
        shutil.copytree(seed, copy)
    else:
        print(f'warning: no seed {seed}; the run starts with empty gamedata', flush=True)
        copy.mkdir()
    env['PS3_GAMEDATA_ROOT'] = str(copy)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--out', type=pathlib.Path, required=True)
    p.add_argument('--start-after', type=float, default=113.0,
                   help='Seconds after launch for single verification frame dump')
    p.add_argument('--duration', type=float, default=25.0)
    p.add_argument('--lead-in', type=float, default=2.0)
    p.add_argument('--res-scale', default='1.5')
    p.add_argument('--binary', type=pathlib.Path, default=None,
                   help='Optional binary override instead of build/game/MotorStormRecomp')
    p.add_argument('--extra-env', action='append', default=[], metavar='KEY=VALUE')
    p.add_argument('--max-race-start', type=float, default=MAX_RACE_START_S,
                   help='Reject a race whose clock started later than this many s after launch')
    p.add_argument('--window-at-clock', type=float, default=None,
                   help='Start the lead-in when the race clock reaches this many s, not right after the '
                        'HUD check, so the window covers the same race time whatever the start (#184)')
    p.add_argument('--sample-out', type=pathlib.Path, default=None,
                   help='Optional sample output path captured AFTER the timed window')
    p.add_argument('--sample-secs', type=int, default=8)
    args = p.parse_args()
    if not OCR.exists():
        OCR.parent.mkdir(exist_ok=True)
        subprocess.run(['swiftc', '-O', str(ROOT / 'tools/ocr_frame.swift'), '-o', str(OCR)], check=True)

    out = args.out.resolve()
    if out.exists():
        raise SystemExit(f'Choose a fresh output directory: {out}')
    require_no_game()
    out.mkdir(parents=True)

    batt = subprocess.run(['pmset', '-g', 'batt'], capture_output=True, text=True)
    (out / 'power.txt').write_text(batt.stdout)

    pad = out / 'pad.txt'
    frame = out / 'frame.ppm'
    log = out / 'native.log'
    pad.write_text('0x0000 0\n')

    env = child_env(os.environ, {
        'MOTORSTORM_LOG': str(log),
        'MOTORSTORM_JOB_CHAIN_DIR': str(out),  # used only with MOTORSTORM_JOB_CHAIN=1, once #186 lands
        'PAD_FILE': str(pad),
        'PAD_SCRIPT': MENU_SCRIPT,
        'PS3RECOMP_METAL_FRAME_DUMP': str(frame),
        'PS3RECOMP_METAL_FRAME_DUMP_AFTER': str(args.start_after),
        'PS3RECOMP_METAL_RES_SCALE': str(args.res_scale),
        'PS3RECOMP_METAL_FPS': '1',
        'PS3_MUTE': '1',
    }, args.extra_env)
    isolate_gamedata(out, env)

    if args.binary is not None:
        wrapper = out / 'launch.command'
        text = (ROOT / 'tools/play-1080p60.command').read_text()
        text = text.replace('cd "$(dirname "$0")/.."', f'cd {str(ROOT)!r}')
        text = text.replace('./build/game/MotorStormRecomp', str(args.binary.resolve()))
        wrapper.write_text(text)
        wrapper.chmod(0o755)
        cmd = ['sh', str(wrapper)]
    else:
        cmd = ['sh', str(ROOT / 'tools/play-1080p60.command')]

    (out / 'config.json').write_text(json.dumps(race_config(env), indent=2) + '\n')

    need = int(round(1280 * float(args.res_scale))) * int(round(720 * float(args.res_scale))) * 3
    child = subprocess.Popen(cmd, cwd=ROOT, env=env, start_new_session=True)
    t0 = time.monotonic()
    try:
        deadline = t0 + max(150.0, args.start_after + 50.0)
        while child.poll() is None and time.monotonic() < deadline:
            if frame.exists():
                data = frame.read_bytes()
                if data.startswith(b'P6\n'):
                    parts = data.split(b'\n', 3)
                    if len(parts) == 4 and len(parts[3]) == need:
                        t_shot = time.monotonic()
                        break
            time.sleep(0.1)
        else:
            raise RuntimeError(f'No complete verification screenshot within deadline (poll={child.poll()})')

        png = out / 'before.png'
        subprocess.run(['sips', '-s', 'format', 'png', str(frame), '--out', str(png)],
                       check=True, capture_output=True)
        label = subprocess.check_output([str(OCR), str(png)], text=True)
        print(f'[{out.name}] before.png ocr={label.strip()!r}', flush=True)
        race_t, race_start = verify_hud(label, args.start_after, args.max_race_start)
        print(f'[{out.name}] race_t={race_t} race_start_s={race_start:.2f}', flush=True)
        if args.window_at_clock is not None:
            # The clock runs at wall rate at every frame rate (CLAUDE.md §5).
            t_open = t_shot + clock_wait(race_t, args.window_at_clock)
            while child.poll() is None and time.monotonic() < t_open:
                time.sleep(0.05)

        # Lead-in before resetting offset, holding forward throttle (R2 = 0x0200).
        t_lead = time.monotonic()
        while child.poll() is None and time.monotonic() - t_lead < args.lead_in:
            if not pad.read_text().strip() or pad.read_text().strip() == '0x0000 0':
                staging = pad.with_suffix('.next')
                staging.write_text('0x0200 4 128 128 128 128\n')
                staging.replace(pad)
            time.sleep(0.025)

        offset = log.stat().st_size
        t_win = time.monotonic()
        while child.poll() is None and time.monotonic() - t_win < args.duration:
            txt = pad.read_text().strip()
            if not txt or txt == '0x0000 0':
                staging = pad.with_suffix('.next')
                staging.write_text('0x0200 4 128 128 128 128\n')
                staging.replace(pad)
            time.sleep(0.025)

        check_window(child.poll(), time.monotonic() - t_win, args.duration)
        end_offset = log.stat().st_size
        with log.open('r', errors='ignore') as f:
            full_log = f.read()
        window_text = full_log.encode('utf-8', 'ignore')[offset:end_offset].decode('utf-8', 'ignore')
        trimmed = window_samples(window_text, args.duration)
        disp, guest, avg_ms, p95_ms, max_ms, g_avg, g_p95, g_max = zip(*trimmed)
        has_guest_ms = None not in g_avg
        qos_lines = [ln for ln in full_log.splitlines() if ln.startswith('[host qos]')]
        result = {
            'run': out.name,
            'power': batt.stdout.strip(),
            'res_scale': args.res_scale,
            'start_after_s': args.start_after,
            'before_race_clock_s': race_t,
            'race_start_s': round(race_start, 2),
            'samples': len(trimmed),
            'guest_fps_mean': round(statistics.mean(guest), 2),
            'guest_fps_min': round(min(guest), 2),
            'guest_fps_max': round(max(guest), 2),
            'display_fps_mean': round(statistics.mean(disp), 2),
            'avg_ms_mean': round(statistics.mean(avg_ms), 2),
            'p95_ms_mean': round(statistics.mean(p95_ms), 2),
            'max_ms_worst': round(max(max_ms), 2),
            # Guest flip-to-flip frame times (#199); avg_ms_* above fall back to them when minimized.
            'guest_avg_ms_mean': round(statistics.mean(g_avg), 2) if has_guest_ms else None,
            'guest_p95_ms_mean': round(statistics.mean(g_p95), 2) if has_guest_ms else None,
            'guest_max_ms_worst': round(max(g_max), 2) if has_guest_ms else None,
            'guest_fps_series': list(guest),
            'p95_ms_series': list(p95_ms),
            'qos_lines': qos_lines,
        }
        (out / 'fps.json').write_text(json.dumps(result, indent=2) + '\n')
        print(
            f'[{out.name}] race_t={race_t}s samples={len(trimmed)} '
            f'guest={result["guest_fps_mean"]:.2f} (min={result["guest_fps_min"]:.2f}) '
            f'disp={result["display_fps_mean"]:.2f} avg_ms={result["avg_ms_mean"]:.2f} '
            f'p95_ms={result["p95_ms_mean"]:.2f} worst_max={result["max_ms_worst"]:.2f}',
            flush=True
        )
        if args.sample_out is not None and child.poll() is None:
            print(f'[{out.name}] sampling pid={child.pid} for {args.sample_secs}s -> {args.sample_out}', flush=True)
            samp = subprocess.Popen(
                ['sample', str(child.pid), str(args.sample_secs), '1', '-file', str(args.sample_out)],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True
            )
            while samp.poll() is None and child.poll() is None:
                txt = pad.read_text().strip()
                if not txt or txt == '0x0000 0':
                    staging = pad.with_suffix('.next')
                    staging.write_text('0x0200 4 128 128 128 128\n')
                    staging.replace(pad)
                time.sleep(0.025)
            sout, _ = samp.communicate(timeout=15)
            print(f'[{out.name}] sample rc={samp.returncode}', flush=True)
            if samp.returncode != 0 or child.poll() is not None:
                raise RuntimeError(f'sample rc={samp.returncode}, game rc={child.poll()}: {sout[-300:]!r}')
    finally:
        stop_child(child)


def stop_child(child, grace=10.0):
    """SIGTERM the launch's process group, then SIGKILL. An exiting group answers EPERM on macOS (#183)."""
    if child.poll() is not None:
        return
    try:
        os.killpg(child.pid, signal.SIGTERM)
    except (ProcessLookupError, PermissionError):
        pass
    try:
        child.wait(timeout=grace)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(child.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            pass
        child.wait(timeout=10)


if __name__ == '__main__':
    main()
