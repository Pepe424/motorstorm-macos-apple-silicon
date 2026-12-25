#!/usr/bin/env python3
"""Preserve tracked edits and new runtime sources against the pinned SDK HEAD."""
import argparse
from pathlib import Path
import subprocess

argparse.ArgumentParser(description=__doc__).parse_args()

root = Path(__file__).resolve().parents[1]
sdk = root / 'vendor/ps3recomp'
target = root / 'patches/ps3recomp-local.patch'
base_commit = (root / 'research/ps3recomp-commit.txt').read_text().strip()
parts = [subprocess.check_output(['git', 'diff', '--binary', base_commit, '--', '.'], cwd=sdk)]
new = subprocess.check_output(['git', 'ls-files', '--others', '--exclude-standard', '-z'], cwd=sdk)
for raw in new.split(b'\0'):
    if not raw:
        continue
    path = raw.decode()
    result = subprocess.run(['git', 'diff', '--no-index', '--binary', '--', '/dev/null', path], cwd=sdk, capture_output=True)
    if result.returncode not in (0, 1):
        raise SystemExit(result.stderr.decode())
    parts.append(result.stdout)
payload = b''.join(parts)
if not payload:
    raise SystemExit(f'Refusing to write empty patch against {base_commit}.')
candidate = target.with_suffix('.patch.tmp')
candidate.write_bytes(payload)
subprocess.run(['git', 'apply', '--reverse', '--check', str(candidate)], cwd=sdk, check=True)
candidate.replace(target)
print(f'Updated {target}: {target.stat().st_size:,} bytes (base {base_commit[:8]}); reverse-apply check passed.')
