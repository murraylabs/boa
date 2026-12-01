#!/usr/bin/env python3
"""Verify ABI-independent archives, extended budgets and legacy byte identity.

All compression is C. This harness generates deterministic inputs and compares
full decoded bytes; a frozen v1 binary can additionally serve as a local oracle.
"""
import argparse
import json
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--binary', type=Path, default=ROOT / 'native/boa')
parser.add_argument('--peer', type=Path, help='other ABI build of boa')
parser.add_argument('--legacy', type=Path, help='frozen v1 encoder, optional')
parser.add_argument('--large', action='store_true', help='also exercise the 8 GiB setting')
args = parser.parse_args()
binary = args.binary.resolve()
peer = args.peer.resolve() if args.peer else None
legacy = args.legacy.resolve() if args.legacy else None
rows = []

with tempfile.TemporaryDirectory(prefix='boa-portable-') as directory:
    work = Path(directory)
    rng = random.Random(580064)
    # Exercise context/symbol eviction and history sliding at -m1, plus runs,
    # long matches, all byte values, empty members and solid model reuse.
    random_text = bytes(rng.randrange(32) + 65 for _ in range(350000))
    contents = {'TEXT': random_text + (b'BOA learns from the stream.\n' * 10000),
                'MATCH': (rng.randbytes(600) + bytes(range(256))) * 100,
                'RUN': b'A' * 50000 + b'B' * 257, 'EMPTY': b''}
    for name, data in contents.items():
        (work / name).write_bytes(data)

    def run(executable, *arguments, success=True):
        result = subprocess.run([str(executable), *map(str, arguments)], cwd=work,
                                capture_output=True, timeout=180)
        assert (result.returncode == 0) == success, (arguments, result.returncode, result.stderr)
        return result

    memories = [1, 2, 7, 15, 16, 64, 256, 1024]
    if args.large:
        memories += [8192]
    for memory in memories:
        for solid in (False, True):
            archive = work / f'm{memory}-s{int(solid)}.b58'
            flags = ['-a', f'-m{memory}', '--force-compress'] + (['-s'] if solid else [])
            run(binary, *flags, archive, *contents)
            data = archive.read_bytes()
            assert data[:4] == b'BOA\0'
            assert data[4] == (0x3a if memory <= 15 else 0x3b)
            assert (data[6] if memory <= 15 else struct.unpack_from('<I', data, 6)[0]) == memory
            output = work / f'out-{memory}-{solid}'
            run(binary, '-x', archive, '--output', output)
            for name, expected in contents.items():
                assert (output / name).read_bytes() == expected
            # The other ABI must produce identical headers AND coded payloads.
            for label, other in [('peer', peer), ('legacy', legacy if memory <= 15 else None)]:
                if other is None or (label == 'peer' and memory > 1024):
                    continue
                other_archive = work / f'{label}-{memory}-{solid}.b58'
                run(other, *flags, other_archive, *contents)
                assert other_archive.read_bytes() == data, (label, memory, solid, 'archive mismatch')
                run(other, '-t', archive)
            rows.append(dict(memory_mib=memory, solid=solid, archive_bytes=len(data), roundtrip=True))

    # Extended flexible archives retain their budget and untouched records on edits.
    archive = work / 'm64-s0.b58'
    run(binary, '-d', archive, 'MATCH')
    run(binary, '-a', archive, 'MATCH')
    run(binary, '-t', archive)
    assert b'64 MiB' in run(binary, '-v', archive).stdout
    run(binary, '-a', '-m15', archive, 'TEXT', success=False)
    if legacy:
        run(legacy, '-t', archive, success=False)

    for value in ['0', '8193', '-1', '+16', '16x', '999999999999999999999999']:
        run(binary, '-a', '-m' + value, work / 'invalid.b58', 'TEXT', success=False)
        assert not (work / 'invalid.b58').exists()
    valid = archive.read_bytes()
    bad_headers = [valid[:8], valid[:4] + b'\x3c' + valid[5:]]
    for memory in [0, 15, 8193, 0xffffffff]:
        bad_headers.append(valid[:6] + struct.pack('<I', memory) + valid[10:])
    for i, data in enumerate(bad_headers):
        bad = work / f'bad-{i}.b58'
        bad.write_bytes(data)
        destination = work / f'bad-out-{i}'
        run(binary, '-x', bad, '--output', destination, success=False)
        assert not destination.exists()

(ROOT / 'results').mkdir(exist_ok=True)
(ROOT / 'results/portable-model.json').write_text(json.dumps(rows, indent=2) + '\n')
print(f'{len(rows)} portable model cases passed; extended edits and malformed headers passed')
