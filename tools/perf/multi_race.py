"""Multi-race run in one process: race, quit, Play again; snapshots each step (B9/B10).
Usage: multi_race.py OUT_DIR [RACES=3] [RES_SCALE=1.5] [BINARY]. Pause-menu pad codes: start 0x0008,
down 0x0040, left 0x0080, cross 0x4000. RSX_ENGINE_PASS_DUMP_TRIGGER + TRIG_RACES=3,4 capture passes."""
import argparse, io, os, re, signal, subprocess, sys, time
from pathlib import Path
from PIL import Image
from run_race import isolate_gamedata, require_no_game

root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
ap.add_argument("out", type=Path, help="fresh output directory")
ap.add_argument("races", type=int, nargs="?", default=3)
ap.add_argument("scale", nargs="?", default="1.5", help="PS3RECOMP_METAL_RES_SCALE")
ap.add_argument("binary", nargs="?", default=str(root / "build/game/MotorStormRecomp"))
args = ap.parse_args()
out = args.out.resolve(); races, scale, binary = args.races, args.scale, args.binary
require_no_game()
out.mkdir(parents=True, exist_ok=False)
pad = out / "pad.txt"; pad.touch()
frame = out / "current.ppm"
env = dict(os.environ, MOTORSTORM_BIN=binary, MOTORSTORM_LOG=str(out / "native.log"), PS3_MUTE="1",
           PS3RECOMP_METAL_BACKGROUND="min", PS3RECOMP_METAL_RES_SCALE=scale,
           MOTORSTORM_VBLANK_HZ="119.88", MOTORSTORM_FRAME_VBLANKS="2",
           PS3RECOMP_METAL_FRAME_DUMP=str(frame), PS3RECOMP_METAL_FRAME_DUMP_EVERY="24",
           PAD_FILE=str(pad),
           PAD_SCRIPT=("18:0x4000,26:0x4000,35:0x4000,45:0x4000,49:0x4000,"
                       "53:0x4000,57:0x20,61:0x20,65:0x4000,80:0x4000,100:0x4000"))
isolate_gamedata(out, env)  # a caller PS3_GAMEDATA_ROOT is kept, as for every other env value here
child = subprocess.Popen(["sh", "tools/play-1080p60.command"], cwd=root, env=env, start_new_session=True)
start = time.monotonic()

def record(m):
    line = f"{time.monotonic() - start:.1f} {m}"; print(line, flush=True)
    with (out / "commands.txt").open("a") as f: f.write(line + "\n")

def snapshot(label):
    try:
        data = frame.read_bytes(); h, dim, mx, px = data.split(b"\n", 3)
        w, hh = map(int, dim.split())
        if h != b"P6" or len(px) != w * hh * 3: return None
    except (OSError, ValueError): return None
    p = out / f"{label}.png"; Image.open(io.BytesIO(data)).save(p); return p

def ocr(label):
    p = snapshot(label)
    if not p: return ""
    return subprocess.check_output([str(root / "build/ocr_frame"), str(p)], text=True, timeout=10).upper()

def press(mask, polls=5):
    deadline = time.monotonic() + 3
    while pad.stat().st_size and child.poll() is None and time.monotonic() < deadline: time.sleep(0.01)
    if child.poll() is not None: raise SystemExit("game exited")
    (out / "pad.next").write_text(f"{mask} {polls} 128 128 128 128\n"); (out / "pad.next").replace(pad)

def wait_for(label, pred, timeout):
    end = time.monotonic() + timeout
    while child.poll() is None and time.monotonic() < end:
        t = ocr(label)
        if pred(t): record(f"{label}: {t.strip()!r}"); return True
        time.sleep(1)
    record(f"{label}: timeout, last {t.strip()!r}" if 't' in dir() else f"{label}: timeout"); return False

is_race = lambda t: "BOOST" in t and "LAP" in t
try:
    time.sleep(95)
    for r in range(1, races + 1):
        if not wait_for(f"r{r}-start", is_race, 120): break
        trig = os.environ.get("RSX_ENGINE_PASS_DUMP_TRIGGER")
        if trig and str(r) in os.environ.get("TRIG_RACES", "").split(","):
            Path(trig).touch(); record(f"r{r} pass dump triggered")
        end = time.monotonic() + (12 if r < races else 25); i = 0
        while time.monotonic() < end:  # drive with boost to pick up mud
            press("0x4200", 4)
            if i % 25 == 0: snapshot(f"r{r}-drive-{i // 25:02}")
            i += 1
        if r == races: break
        press("0x0000", 4); time.sleep(1)
        for _ in range(4):
            press("0x0008", 8)
            if wait_for(f"r{r}-pause", lambda t: "QUIT" in t, 10): break
        else: break
        for _ in range(2): press("0x0040"); time.sleep(0.65)
        snapshot(f"r{r}-quitsel"); press("0x4000"); time.sleep(2)
        # confirm dialogs / Play / vehicle select: press cross until the race HUD shows
        for k in range(40):
            t = ocr(f"r{r}-menu-{k:02}")
            record(f"r{r} menu {k}: {t.strip()[:120]!r}")
            if is_race(t): break
            if ("SURE" in t and "QUIT" in t) or ("\nYES\n" in t and "\nNO\n" in t): press("0x0080"); time.sleep(0.65)
            press("0x4000"); time.sleep(3)
finally:
    if child.poll() is None:
        os.killpg(child.pid, signal.SIGTERM)
        try: child.wait(timeout=4)
        except subprocess.TimeoutExpired: os.killpg(child.pid, signal.SIGKILL)
    record(f"exit {child.returncode}")
