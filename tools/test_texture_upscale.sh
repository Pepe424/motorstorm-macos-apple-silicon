#!/bin/sh
# Offline texture upscaler (#469): synthetic dumps -> BC7 packs, checked against the pack contract.
set -eu
cd "$(dirname "$0")/.."
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
rt=vendor/ps3recomp
fail() { echo "FAIL: $1"; tail -20 "$out/log"; exit 1; }
# run WANTED_EXIT WANTED_TEXT ARGS...
run() {
    code=$1 text=$2; shift 2
    rc=0; "$out/TextureUpscale" "$@" >"$out/log" 2>&1 || rc=$?
    [ "$rc" -eq "$code" ] || fail "exit $rc instead of $code: $*"
    grep -qF -- "$text" "$out/log" || fail "no '$text': $*"
}
sh tools/texture_pack/build.sh "$out/TextureUpscale"
clang -std=gnu17 -Wall -Wextra -fsanitize=address,undefined -I$rt/include -I$rt/libs/video -I$rt/third_party/bcdec \
    port/tests/test_texture_upscale.c $rt/libs/video/rsx_texture_layout.c -o "$out/check"
mkdir "$out/dump" "$out/bad"
"$out/check" make "$out/dump"
all="--dump-dir $out/dump --verify-roundtrip"

run 0 "--mips authored     level 0 is upscaled, level n+1 is authored level n unchanged (default)" --help
run 0 "converted 6, current 0, skipped 2, failed 0" $all --out-dir "$out/sharp"
"$out/check" check "$out/sharp" authored
run 0 "converted 0, current 6, skipped 2, failed 0" $all --out-dir "$out/sharp" --mips authored
for pack in "$out"/sharp/*.rsxbc7; do break; done
printf x >>"$pack"                                                  # a damaged entry is converted again
run 0 "converted 1, current 5, skipped 2, failed 0" $all --out-dir "$out/sharp" --mips authored
"$out/check" check "$out/sharp" authored
key=$(basename "$pack" .rsxbc7)
run 0 "converted 0, current 5, skipped 3, failed 0" $all --out-dir "$out/sharp" --exclude "$key"
[ ! -e "$pack" ] || fail "an excluded texture kept its pack entry"
run 0 "converted 6, current 0, skipped 2, failed 0" $all --out-dir "$out/sharp" --mips upscale    # new recipe
"$out/check" check "$out/sharp" sharp
echo "PASS: cache, damaged entry, exclusion and recipe change"

for kind in image array; do
    python3 port/tests/make_upscale_mlmodel.py "$out/$kind.mlmodel" 2 64 $kind
    run 0 "converted 6, current 0, skipped 2, failed 0" $all --out-dir "$out/$kind" --model "$out/$kind.mlmodel" --halo 8 --mips upscale
    grep "compute:" "$out/log"
    "$out/check" check "$out/$kind" nearest
done
python3 port/tests/make_upscale_mlmodel.py "$out/x3.mlmodel" 3 64 image
run 1 "not a 2x RGB image" $all --out-dir "$out/x3" --model "$out/x3.mlmodel" --halo 8
run 2 "no model at" $all --out-dir "$out/x3" --model "$out/none.mlpackage"
echo "PASS: Core ML model tiles, wrong scale and missing model"

for dump in "$out"/dump/*.rsxdump; do break; done
head -c 40 "$dump" >"$out/bad/$(basename "$dump")"                  # truncated
cp "$dump" "$out/bad/00000000000000000000000000000000.rsxdump"      # wrong name
run 1 "failed 2" --dump-dir "$out/bad" --out-dir "$out/badpack"
echo "PASS: damaged dumps are rejected"
