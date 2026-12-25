#!/usr/bin/env python3
"""Refresh the macOS SPU lift, including opt-in WWS job overlays.

Reuses ps3recomp's signature matching and job-module lifter. Extracts only
headers within the hash-verified retail executable; unsupported instruction
counts must be reviewed before promoting this experiment to the default.
"""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
STAMP_NAME = 'motorstorm_spu.sha256'
EBOOT = 'game/PS3_GAME/USRDIR/EBOOT.elf'
MOVE_SPU_ASIDE = ('If port/spu is a symlink or is non-empty without a valid inventory.json, '
                  'move port/spu to an unused path before retrying. '
                  'If port/spu.previous exists, move it to an unused path before retrying.')
SDK_SOURCES = (
    'build_spu_workloads.py', 'elf_parser.py', 'find_spu_functions.py',
    'lift_jobmods.py', 'spu_disasm.py', 'spu_elf.py', 'spu_lifter.py',
    'spu_program_pipeline.py', 'wrap_spu_elf.py',
)


def sdk_dir():
    override = os.environ.get('PS3RECOMP_DIR')
    return (ROOT / 'port' / override).resolve() if override else ROOT / 'vendor/ps3recomp'


def source_fingerprint(sdk):
    sources = [sdk / 'tools' / name for name in SDK_SOURCES]
    sources += [ROOT / 'tools' / name for name in
                ('lift_motorstorm_audio.py', 'lift_motorstorm_jobs.py', 'lift_policy.py')]
    # Fixed-width hashes preserve file boundaries without embedding checkout paths.
    return hashlib.sha256(b''.join(hashlib.sha256(path.read_bytes()).digest()
                                   for path in sources)).hexdigest().encode('ascii') + b'\n'


def gate_registration(source):
    source = source.replace('#include <stdint.h>', '#include <stdint.h>\n#include <stdlib.h>\n#include <stdio.h>\n#include <string.h>')
    return source.replace('void port_jobmods_register_all(void)\n{',
                            'void port_jobmods_register_all(void)\n{\n'
                            '    /* App launch settings arrive after constructors. Retry at game boot,\n'
                            '     * but register only once when a CLI already enabled the constructor.\n'
                            '     * Only the exact value 1 enables them (0 or empty keeps the SPU bodies). */\n'
                            '    static int registered;\n'
                            '    const char* e = getenv("MOTORSTORM_NATIVE_JOBS");\n'
                            '    if (registered || !e || strcmp(e, "1")) return;\n'
                            '    registered = 1;\n'
                            '    fprintf(stderr, "[native-jobs] registering 10 compiled WWS modules\\n");')


def read_game():
    data = (ROOT / EBOOT).read_bytes()
    if hashlib.sha256(data).hexdigest() != '983baf06f5357a66b3f97fd5ac20252b50a4161b6373ba290c8206a833250c0d':
        raise SystemExit('Unsupported MotorStorm executable: refusing SPU lift.')
    return data


def lift_jobs(sdk, spu, data, lock_fd):
    out = spu / 'jobmods'
    out.mkdir(parents=True, exist_ok=True)
    position = 0
    names = set()
    while True:
        position = data.find(bytes.fromhex('c0dec0de'), position)
        if position < 0:
            break
        base = position - 32
        position += 4
        if base < 0 or not all(data[base+i] in (0x42, 0x43) for i in (0, 4, 8, 12)):
            continue
        entry, size = struct.unpack_from('>II', data, base + 16)
        assert 0x30 <= entry < size < 0x3c000 and base + size <= len(data)
        raw = data[base:base+size]
        digest = hashlib.sha1(raw).hexdigest()[:12]
        name = f'jobmod_{digest}_e{entry:04X}'
        (out / f'{name}.bin').write_bytes(raw)
        names.add(name)
    assert len(names) == 10
    registration = spu / 'jobmods_register.c'
    subprocess.run([sys.executable, str(sdk / 'tools/lift_jobmods.py'),
                    '--jobmods', str(out), '--out', str(spu),
                    '--register', str(registration)], check=True, pass_fds=(lock_fd,))
    # lift_jobmods.py can exit zero after skipping individual failures.
    manifest = json.loads((spu / 'jobmods_manifest.json').read_text())
    if {module['name'] for module in manifest} != names:
        raise SystemExit('Incomplete WWS job module lift. See lifter output above.')
    for path in spu.glob('jobmod_*/*.[ch]'):
        path.write_text(path.read_text().replace('../../runtime/spu/', ''))
    registration.write_text(gate_registration(registration.read_text()))


def lift_spu(sdk, spu, data, lock_fd):
    subprocess.run([sys.executable, str(sdk / 'tools/build_spu_workloads.py'),
                    '--input', str(ROOT / EBOOT),
                    '--lifted', str(spu), '--out', str(spu / 'spu_workloads.c'),
                    '--constructor', '--title', 'MotorStorm'], check=True, pass_fds=(lock_fd,))
    env = dict(os.environ, PS3RECOMP_DIR=str(sdk))
    subprocess.run([sys.executable, str(ROOT / 'tools/lift_policy.py')], env=env, check=True, pass_fds=(lock_fd,))
    lift_jobs(sdk, spu, data, lock_fd)
    subprocess.run([sys.executable, str(ROOT / 'tools/lift_motorstorm_audio.py')], env=env, check=True, pass_fds=(lock_fd,))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='Verify the macOS SPU lift stamp.')
    mode.add_argument('--jobs-only', action='store_true', help='Generate only the WWS job overlays.')
    args = parser.parse_args()
    sdk = sdk_dir()
    spu = ROOT / 'port/spu'
    stamp = spu / STAMP_NAME
    if args.check:
        try:
            if stamp.read_bytes() == source_fingerprint(sdk):
                return
            reason = 'source fingerprint mismatch'
        except OSError as error:
            reason = str(error)
        prefix = '' if sdk == ROOT / 'vendor/ps3recomp' else f'PS3RECOMP_DIR={shlex.quote(str(sdk))} '
        raise SystemExit(f'error: cannot verify {stamp} against {sdk}: {reason}\n'
                         f'{MOVE_SPU_ASIDE}\n'
                         f'Re-lift: {prefix}python3 tools/lift_motorstorm_jobs.py')

    # Keep one inode across lifts. Active child tools retain the lock if this process dies.
    lock_path = spu.parent / '.spu-lift.lock'
    with lock_path.open('a') as lock:
        lock_fd = lock.fileno()
        try:
            fcntl.flock(lock_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit(f'error: SPU lift already running in {ROOT}') from None

        if spu.is_symlink():
            raise SystemExit(f'error: {spu} is a symlink. {MOVE_SPU_ASIDE}')
        data = read_game()
        fingerprint = None if args.jobs_only else source_fingerprint(sdk)
        stamp.unlink(missing_ok=True)
        if args.jobs_only:
            lift_jobs(sdk, spu, data, lock_fd)
            return
        lift_spu(sdk, spu, data, lock_fd)
        if fingerprint != source_fingerprint(sdk):
            raise SystemExit('SPU lifter sources changed during generation. Run the lift again.')
        stamp.write_bytes(fingerprint)


if __name__ == "__main__":
    main()
