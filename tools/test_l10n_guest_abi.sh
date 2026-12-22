#!/bin/sh
# cellL10n guest-ABI handlers (UCS2toUTF8 & co., #134) on guest memory.
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
clang -std=gnu17 -Ivendor/ps3recomp/include \
  vendor/ps3recomp/libs/font/tests/test_l10n_guest_abi.c -o "$test_dir/test"
"$test_dir/test"
