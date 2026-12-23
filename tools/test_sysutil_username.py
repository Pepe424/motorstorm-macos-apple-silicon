#!/usr/bin/env python3
"""Build and run the player name test (#111): precedence, trimming, UTF-8 truncation, guest API, cellUserInfoGetStat."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1] / "vendor/ps3recomp"
env = {k: v for k, v in os.environ.items() if k not in ("PS3_USERNAME", "MOTORSTORM_USERNAME")}
flags = ["-Wl,-dead_strip", "-framework", "CoreFoundation"] if sys.platform == "darwin" else ["-Wl,--gc-sections"]
with tempfile.TemporaryDirectory(prefix="sysutil-username-") as tmp:
    binary = Path(tmp) / "test_sysutil_username"
    subprocess.run([
        os.environ.get("CC", "cc"), "-std=gnu17", "-O1", "-UNDEBUG", "-Wall", "-Werror=implicit-function-declaration",
        "-ffunction-sections", "-fdata-sections", "-I" + str(root / "include"),
        str(root / "libs/system/tests/test_sysutil_username.c"),
        str(root / "libs/system/cellSysutil.c"),
        str(root / "libs/system/cellUserInfo.c"),
        "-pthread", *flags, "-o", str(binary),
    ], check=True, timeout=60, env=env, cwd=tmp)
    subprocess.run([str(binary)], check=True, timeout=30, env=env, cwd=tmp)
