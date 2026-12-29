#!/bin/sh
# Texture layout, decode and content-key tests (no GPU).
set -eu
cd "$(dirname "$0")/../vendor/ps3recomp"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
clang -std=gnu17 -Wall -Wextra -fsanitize=address,undefined -Iinclude -Ilibs/video \
    libs/video/tests/test_texture_layout.c libs/video/rsx_texture_layout.c -o "$out/test"
"$out/test"
