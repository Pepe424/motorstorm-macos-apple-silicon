#!/usr/bin/env python3
"""Replay audited unit-091 FIFO fixtures. Optional interleaved Apple M1 benchmark."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import patch_fifo_pack
import specialize_ppu_locals as p


def check_patcher(source):
    changed = patch_fifo_pack.patch(source)
    for address in patch_fifo_pack.HASHES:
        damaged = source.replace(p.body(source, address), '        return;\n', 1)
        try:
            patch_fifo_pack.patch(damaged)
        except ValueError:
            pass
        else:
            raise AssertionError(f'Changed func_{address} accepted')
    for damaged in (source + patch_fifo_pack.ENTRY, source + patch_fifo_pack.NEXT,
                    source.replace('loc_00D2F6B8:', 'loc_missing:')):
        try:
            patch_fifo_pack.patch(damaged)
        except ValueError:
            pass
        else:
            raise AssertionError('Changed or ambiguous marker accepted')
    return changed


def run(lift, work, benchmark):
    source = (lift / 'ppu_recomp_091.cpp').read_text()
    changed = check_patcher(source)
    print('PASS FIFO patcher rejection checks', flush=True)
    (work / 'fifo_prelude.inc').write_text(source[:p.FUNCTION.search(source).start()])
    for name, text in (('reference', source), ('candidate', changed)):
        functions = [m[0] for m in p.FUNCTION.finditer(text)
                     if m[1] in (*patch_fifo_pack.HASHES, '00D28B48')]
        for address in patch_fifo_pack.HASHES:
            functions = [f.replace(f'func_{address}', f'{name}_{address}') for f in functions]
        extracted = '\n'.join(functions)
        if not benchmark:
            extracted = extracted.replace('loc_00D2F7D8:\n',
                                          'loc_00D2F7D8:\n        record_loop_exit(ctx);\n')
        (work / f'{name}.inc').write_text(extracted)

    root = p.ROOT
    sdk = root / 'vendor/ps3recomp'
    includes = ['-I' + str(d) for d in (work, lift, root / 'port', sdk / 'include',
                                         sdk / 'runtime/ppu', sdk / 'runtime/memory', sdk / 'libs/video')]
    modes = [('O2', ['-O2']), ('O3', ['-O3']),
             ('asan-ubsan', ['-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all'])]
    if benchmark:
        modes = [('apple-m1', ['-O3', '-mcpu=apple-m1', '-DFIFO_BENCH'])]
    for name, flags in modes:
        objects = []
        for source in (sdk / 'runtime/memory/guest_read_sync.c', sdk / 'libs/video/rsx_commands.c'):
            obj = work / (source.stem + '.o')
            defines = ['-Dvm_write32=fifo_rsx_guest_write32'] if source.stem == 'rsx_commands' else []
            subprocess.run(['clang', '-std=gnu17', *flags, *defines, *includes, '-c', str(source), '-o', str(obj)],
                           check=True)
            objects.append(str(obj))
        binary = work / name
        subprocess.run(['clang++', '-std=gnu++20', '-UNDEBUG', '-fno-strict-aliasing', *flags,
                        *includes, str(root / 'port/tests/test_fifo_pack.cpp'), *objects,
                        '-o', str(binary)], check=True)
        print(name, flush=True)
        env = dict(os.environ, MOTORSTORM_FIFO_PACK='1')
        subprocess.run([str(binary)], check=True, env=env)
        if not benchmark:
            for setting in (None, '0', '10'):
                if setting is None:
                    env.pop('MOTORSTORM_FIFO_PACK')
                else:
                    env['MOTORSTORM_FIFO_PACK'] = setting
                print(f'MOTORSTORM_FIFO_PACK={setting if setting is not None else "unset"}', flush=True)
                subprocess.run([str(binary), '--disabled'], check=True, env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lift', type=Path, help='Directory containing the unit 091 lift (default: port/recompiled)')
    parser.add_argument('--bench', type=Path, help='Existing scratch directory for Apple M1 benchmark')
    args = parser.parse_args()
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    lift = args.lift if args.lift is not None else p.ROOT / 'port/recompiled'
    if not (lift / 'ppu_recomp_091.cpp').is_file():
        if args.lift is not None or args.bench:
            parser.error(f'no unit 091 lift in {lift}')
        parser.exit(0, f'SKIP: no unit 091 lift in {lift}. Pass --lift to run the fixtures.\n')
    if args.bench:
        run(lift, args.bench, True)
    else:
        with tempfile.TemporaryDirectory(prefix='motorstorm-fifo-pack-') as work:
            run(lift, Path(work), False)


if __name__ == '__main__':
    main()
