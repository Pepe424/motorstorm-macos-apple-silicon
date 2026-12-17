#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
# The pinned snapshot contains the original builder (build_xcode_runtime.py),
# archived from the commit in port/macos-baseline.json.
exec python3 tools/build_macos_runtime.py --build-only
