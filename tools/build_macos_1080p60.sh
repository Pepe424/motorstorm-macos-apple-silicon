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
# Resolve RECOMP_DIR and PS3RECOMP_DIR as cmake 4.5 and port/CMakeLists.txt
# will: the build cache, then -D/-U left to right (after this wrapper's own
# -DPS3RECOMP_DIR), else the defaults. EXTRA_CMAKE_ARGS may only hold -D, -U,
# and --fresh. Anything else, a protected variable, a project hook in the
# reused cache or environment, or a directory entry this cannot model fails
# here, before cmake runs.
dirs=$(python3 -c 'import fnmatch, os, re, sys
V = r"=(.*[^\r\t ]|[\r\t ]*)[\r\t ]*"
def entry(s):  # cmState::ParseCacheEntry: ["]key["][:type]=value -> (key, type or None, value)
    for i, p in enumerate((r"\"([^\"]*)\":([^=]*)", r"([^=:]*):([^=]*)", r"\"([^\"]*)\"()", r"([^=]*)()")):
        m = re.fullmatch(p + V, s, re.S)
        if m:
            k, t, v = m.groups()
            return k, t if i < 2 else None, v[1:-1] if len(v) > 1 and v[0] == v[-1] == "\x27" else v
def die(why):
    sys.exit("error: cannot vouch for this cmake configure: " + why)
def checked(t, v, where):  # The modeled subset; :STATIC/:INTERNAL survive -U, ; and ~ expand.
    if t not in (None, "UNINITIALIZED", "PATH", "FILEPATH", "STRING") or ";" in v or v.startswith("~") or "\n" in v:
        die(where)
    return t, v
match = lambda k, pats: any(fnmatch.fnmatchcase(k, p) for p in pats)
# Code injection, configure-time check, and the wrapper include must stay as set.
PROTECTED = ("CMAKE_PROJECT_*", "CMAKE_TOOLCHAIN_FILE", "CMAKE_USER_MAKE_RULES_OVERRIDE*",
             "CMAKE_HOME_DIRECTORY", "CMAKE_MODULE_PATH", "MOTORSTORM_CHECK_RECOMP_PREAMBLE", "Python3_*")
# Names a -U pattern must not reach: every protected key, spelled out.
GUARDED = ("CMAKE_PROJECT_MotorStormRecomp_INCLUDE", "CMAKE_PROJECT_MotorStormRecomp_INCLUDE_BEFORE",
           "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE", "CMAKE_PROJECT_NAME",
           "CMAKE_TOOLCHAIN_FILE", "CMAKE_USER_MAKE_RULES_OVERRIDE", "CMAKE_USER_MAKE_RULES_OVERRIDE_C",
           "CMAKE_USER_MAKE_RULES_OVERRIDE_CXX", "CMAKE_USER_MAKE_RULES_OVERRIDE_OBJC",
           "CMAKE_HOME_DIRECTORY", "CMAKE_MODULE_PATH", "MOTORSTORM_CHECK_RECOMP_PREAMBLE",
           "Python3_EXECUTABLE", "Python3_ROOT_DIR")
# Cached hooks that run code or pick the check interpreter; the wrapper include is the one allowed.
HOOKS = ("CMAKE_PROJECT_*INCLUDE*", "CMAKE_TOOLCHAIN_FILE", "CMAKE_USER_MAKE_RULES_OVERRIDE*",
         "CMAKE_MODULE_PATH", "Python3_*")
cache, include, args = sys.argv[1], sys.argv[2], iter(sys.argv[3:])
cur = {"RECOMP_DIR": None, "PS3RECOMP_DIR": None}  # (type, value) of each cache entry
if os.environ.get("CMAKE_TOOLCHAIN_FILE"):
    die("CMAKE_TOOLCHAIN_FILE is set in the environment")
if "--fresh" not in sys.argv and os.path.isfile(cache):
    for line in open(cache, errors="replace"):
        e = entry(line.lstrip().rstrip("\n"))
        if not e or line.lstrip().startswith(("#", "//")) or "-" in e[0]:  # KEY-ADVANCED etc. are properties
            continue
        if e[0] in cur:
            cur[e[0]] = checked(*e[1:], cache + ": " + line.strip())
        elif match(e[0], HOOKS) and e[2] and (e[0], e[2]) != ("CMAKE_PROJECT_MotorStormRecomp_INCLUDE", include):
            die(cache + ": " + line.strip() + " (project hook; reconfigure with --fresh)")
for a in args:
    if a == "--fresh":
        continue
    if a[:2] not in ("-D", "-U"):
        die(a + " (EXTRA_CMAKE_ARGS takes only -D, -U, and --fresh)")
    s = a[2:] or next(args, None)
    if s is None or s.startswith(("-", "=")):  # cmake strips -D=/-U= but nothing here models it
        die(a + " " + (s or "") + " (missing value or attached =)")
    if a[:2] == "-U":
        if "[" in s or any(fnmatch.fnmatchcase(n, s) for n in GUARDED):
            die("-U " + s)
        for k in cur:
            if fnmatch.fnmatchcase(k, s):
                cur[k] = None
        continue
    e = entry(s)
    if e is None or match(e[0], PROTECTED):
        die("-D " + s)
    if e[0] in cur:
        cur[e[0]] = checked(*e[1:], "-D " + s)
typ, val = cur["RECOMP_DIR"] or ("PATH", "recompiled")
# set(CACHE PATH) makes untyped values absolute from here; the rest are
# made absolute from port/ by get_filename_component.
print(os.path.abspath(os.path.join("." if typ in (None, "UNINITIALIZED") and val else "port", val.replace("\\", "/"))))
sdk = cur["PS3RECOMP_DIR"]  # unset falls back to port/../.., always made absolute from port/
print(os.path.abspath(os.path.join("port", sdk[1].replace("\\", "/") if sdk else "../..")))' \
    "$build/CMakeCache.txt" "$PWD/tools/macos_runtime_options.cmake" \
    "-DPS3RECOMP_DIR=$PWD/vendor/ps3recomp" ${EXTRA_CMAKE_ARGS:-})
recomp_dir=${dirs%%
*}
ps3recomp_dir=${dirs#*
}
header="$recomp_dir/ppu_recomp.h"
if [ ! -f "$header" ]; then
    if [ "$recomp_dir" != "$(pwd -P)/port/recompiled" ]; then
        echo "error: RECOMP_DIR has no ppu_recomp.h: $header" >&2
        exit 1
    fi
    sh tools/analyze_game.sh
    python3 tools/lift_motorstorm_audio.py
fi
# The lift's header must start with the effective SDK's lifter preamble (inline
# store gates, memory model); an older lift would otherwise rebuild silently (#81).
lifter="$ps3recomp_dir/tools/ppu_lifter.py"
if [ ! -f "$lifter" ]; then
    echo "error: PS3RECOMP_DIR has no tools/ppu_lifter.py: $lifter" >&2
    exit 1
fi
if ! python3 -c 'import sys; sys.path.insert(0, sys.argv[1])
from ppu_lifter import HEADER_PREAMBLE
sys.exit(not open(sys.argv[2]).read().startswith(HEADER_PREAMBLE))' "$ps3recomp_dir/tools" "$header"; then
    echo "error: $header predates $lifter." >&2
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
    -DMOTORSTORM_CHECK_RECOMP_PREAMBLE=ON ${EXTRA_CMAKE_ARGS:-}
# Build only a graph that this configure generated.
if [ ! -f "$build/build.ninja" ]; then
    echo "error: cmake did not generate $build/build.ninja" >&2
    exit 1
fi
cmake --build "$build"
