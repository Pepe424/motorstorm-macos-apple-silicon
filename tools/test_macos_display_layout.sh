#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/test_macos_display_layout"
cc -Wall -Wextra -Werror -O2 port/tests/test_macos_display_layout.c -lm -o "$out"
"$out"
rm -f "$out"
