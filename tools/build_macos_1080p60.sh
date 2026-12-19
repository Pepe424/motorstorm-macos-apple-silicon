#!/bin/sh
# Build the macOS 1080p/60 development runner into build/game.
# Needs vendor/ps3recomp at research/ps3recomp-commit.txt with
# patches/ps3recomp-local.patch applied, and game/ (see README).
set -eu
CDPATH= cd "$(dirname "$0")/.."
# BUILD_DIR, PGO_PROFILE, and EXTRA_FLAGS allow PGO/tuning builds.
build="${BUILD_DIR:-build/game}"
# Split EXTRA_CMAKE_ARGS into whitespace-delimited arguments without globbing.
set -f
# Resolve RECOMP_DIR as cmake 4.5 and port/CMakeLists.txt will: the build
# cache, then -D/-U left to right, else port/recompiled. Fail on inputs whose
# effect on RECOMP_DIR this cannot model (-C, --preset, -S, -B, odd types).
recomp_dir=$(python3 -c 'import fnmatch, os, re, sys
V = r"=(.*[^\r\t ]|[\r\t ]*)[\r\t ]*"
def entry(s):  # cmState::ParseCacheEntry: ["]key["][:type]=value -> (key, type, value)
    for p in (r"\"([^\"]*)\":([^=]*)", r"([^=:]*):([^=]*)", r"\"([^\"]*)\"()", r"([^=]*)()"):
        m = re.fullmatch(p + V, s, re.S)
        if m:
            k, t, v = m.groups()
            return k, t, v[1:-1] if len(v) > 1 and v[0] == v[-1] == "\x27" else v
def die(why):
    sys.exit("error: cannot tell which RECOMP_DIR cmake will use: " + why)
cache, args = sys.argv[1], iter(sys.argv[2:])
cur = None  # (type, value) of the RECOMP_DIR cache entry
if "--fresh" not in sys.argv and os.path.isfile(cache):
    for line in open(cache, errors="replace"):
        e = entry(line.lstrip().rstrip("\n"))
        if e and e[0] == "RECOMP_DIR" and not line.lstrip().startswith(("#", "//")):
            cur = e[1:]
for a in args:
    if a.startswith(("-C", "--preset", "-S", "-B")):
        die(a)
    if a[:2] in ("-D", "-U"):
        s = a[2:] or next(args, None)
        if s is None:
            die(a + " has no value")
        if a[:2] == "-U":
            if "[" in s:
                die("-U " + s + " (bracket globs)")
            if fnmatch.fnmatchcase("RECOMP_DIR", s):
                cur = None
        elif entry(s) is None:
            die(a)
        elif entry(s)[0] == "RECOMP_DIR":
            cur = entry(s)[1:]
typ, val = cur or ("PATH", "recompiled")
if typ not in ("", "UNINITIALIZED", "PATH", "FILEPATH", "STRING"):
    die("type " + typ)
val = val.replace("\\", "/")
# set(CACHE PATH) makes untyped values absolute from here; the rest are
# made absolute from port/ by get_filename_component.
base = "." if typ in ("", "UNINITIALIZED") and val else "port"
print(os.path.abspath(os.path.join(base, val)))' "$build/CMakeCache.txt" ${EXTRA_CMAKE_ARGS:-})
header="$recomp_dir/ppu_recomp.h"
if [ ! -f "$header" ]; then
    if [ "$recomp_dir" != "$(pwd -P)/port/recompiled" ]; then
        echo "error: RECOMP_DIR has no ppu_recomp.h: $header" >&2
        exit 1
    fi
    sh tools/analyze_game.sh
    python3 tools/lift_motorstorm_audio.py
fi
# The lift's header must start with the current lifter preamble (inline store
# gates, memory model); an older lift would otherwise rebuild silently (#81).
if ! python3 -c 'import sys; sys.path.insert(0, "vendor/ps3recomp/tools")
from ppu_lifter import HEADER_PREAMBLE
sys.exit(not open(sys.argv[1]).read().startswith(HEADER_PREAMBLE))' "$header"; then
    echo "error: $header predates vendor/ps3recomp/tools/ppu_lifter.py." >&2
    echo "Re-lift: sh tools/analyze_game.sh && python3 tools/lift_motorstorm_audio.py" >&2
    exit 1
fi
base_flags="${EXTRA_FLAGS:--mcpu=apple-m1}"
if [ -n "${PGO_PROFILE:-}" ]; then
    base_flags="$base_flags -fprofile-instr-use=$PGO_PROFILE -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date"
fi
# No MOTORSTORM_INLINE_STORES: upstream ppu_recomp.h inlines guest stores itself.
cmake -S port -B "$build" -G Ninja \
    "-DCMAKE_C_FLAGS=$base_flags" "-DCMAKE_CXX_FLAGS=$base_flags" \
    "-DCMAKE_OBJC_FLAGS=$base_flags" "-DCMAKE_EXE_LINKER_FLAGS=$base_flags" \
    -DPS3RECOMP_DIR="$PWD/vendor/ps3recomp" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DPS3RECOMP_FFMPEG_RUNTIME=ON \
    -DMOTORSTORM_CULL_SCOPE=ON -DMOTORSTORM_NEON_VMX=ON -DMOTORSTORM_FRAME_STEP_HOOK=ON \
    "-DMOTORSTORM_NEON_VMX_UNITS=000;001;002;003;004;005;006;007;008;009;010;011;012;013;014;015;016;017;018;019;020;021;022;023;024;025;026;027;028;029;030;031;032;033;034;035;036;037;038;039;040;041;042;043;044;045;046;047;048;049;050;051;052;053;054;055;056;057;058;059;060;061;062;063;064;065;066;067;068;069;070;071;072;073;074;075;076;077;078;079;080;081;082;083;084;085;086;087;088;089;090;091;092;093;094;095" \
    -DMOTORSTORM_NEON_ARITHMETIC=ON -DMOTORSTORM_JOB_ARITHMETIC=OFF \
    -DMOTORSTORM_SPU_THREAD_RTZ=ON -DMOTORSTORM_SPU_LS_NEON=ON -DMOTORSTORM_SPU_LS_DIAGNOSTICS=OFF \
    -DMOTORSTORM_PPU_LOCALS=ON -DMOTORSTORM_PPU_LOCALS_ALL=ON -DMOTORSTORM_NATIVE_COPY=ON -DMOTORSTORM_AUDIO_FILTER_NATIVE=ON -DMOTORSTORM_JOB_MERGE=ON \
    -DMOTORSTORM_NATIVE_GEOMETRY=ON -DMOTORSTORM_SPU_SHUFB_NEON=ON -DMOTORSTORM_RUNTIME_THINLTO=OFF \
    -DMOTORSTORM_MACOS_HOT_THINLTO=ON -DMOTORSTORM_MACOS_JOB_CALL_MERGE=ON \
    -DCMAKE_PROJECT_MotorStormRecomp_INCLUDE="$PWD/tools/macos_runtime_options.cmake" \
    ${EXTRA_CMAKE_ARGS:-}
cmake --build "$build"
