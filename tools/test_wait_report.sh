#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
for on in 1 0; do
    clang++ -std=c++17 ${CXXFLAGS:-} -UNDEBUG -DPS3_PASSIVE_METRICS=$on -Ivendor/ps3recomp/include \
        port/tests/test_wait_report.cpp -o "$test_dir/wait_report$on"
    "$test_dir/wait_report$on"
done
nm "$test_dir/wait_report1" | grep -q g_ps3_waits
! nm "$test_dir/wait_report0" | grep -q motorstorm_wait_report_start
