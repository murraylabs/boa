#!/usr/bin/env python3
"""Measure C BOA's memory settings on a bounded input prefix and verify each decode."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('input', type=Path)
parser.add_argument('--bytes', type=int, default=10_000_000)
parser.add_argument('--memory', type=int, nargs='+', default=[15, 64, 256, 1024])
parser.add_argument('--binary', type=Path, default=ROOT / 'native/boa')
parser.add_argument('--legacy', type=Path, help='optional frozen v1 binary for byte-identity comparison')
args = parser.parse_args()
if not 0 < args.bytes < 2**31:
    parser.error('--bytes must be between 1 and 2147483647')
(ROOT / 'work').mkdir(exist_ok=True)
work = Path(tempfile.mkdtemp(prefix='memory-benchmark-', dir=ROOT / 'work'))
with args.input.open('rb') as source:
    data = source.read(args.bytes)
if len(data) != args.bytes:
    parser.error('input is shorter than the requested prefix')
(work / 'SAMPLE').write_bytes(data)
expected = hashlib.sha256(data).hexdigest()
del data
report = dict(input=str(args.input.resolve()), prefix_bytes=args.bytes, sample_sha256=expected,
              platform=platform.platform(), binary_sha256=hashlib.sha256(args.binary.read_bytes()).hexdigest(),
              artifact_directory=str(work), measurements=[])


def timed(label, command):
    timing = work / f'{label}.time'
    with (work / f'{label}.log').open('w') as log:
        subprocess.run(['/usr/bin/time', '-f', '%e %U %S %M', '-o', str(timing), *command],
                       cwd=work, stdout=log, stderr=log, check=True)
    elapsed, user, system, rss = timing.read_text().split()
    return dict(elapsed_seconds=float(elapsed), cpu_seconds=float(user) + float(system), peak_rss_kib=int(rss))


binary = str(args.binary.resolve())
for memory in args.memory:
    name = f'm{memory}'
    archive = work / f'{name}.b58'
    encoded = timed(name + '-encode', [binary, '-a', f'-m{memory}', str(archive), 'SAMPLE'])
    output = work / (name + '-decoded')
    decoded = timed(name + '-decode', [binary, '-x', str(archive), '--output', str(output)])
    assert hashlib.sha256((output / 'SAMPLE').read_bytes()).hexdigest() == expected
    row = dict(memory_mib=memory, archive_bytes=archive.stat().st_size,
               encode=encoded, decode=decoded, sha256_verified=True)
    report['measurements'].append(row)
    (work / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(row), flush=True)
if args.legacy and 15 in args.memory:
    archive = work / 'legacy.b58'
    report['legacy_encode'] = timed('legacy-encode', [str(args.legacy.resolve()), '-a', '-m15', str(archive), 'SAMPLE'])
    report['legacy_archive_identical'] = archive.read_bytes() == (work / 'm15.b58').read_bytes()
    assert report['legacy_archive_identical']
(work / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
(ROOT / 'results').mkdir(exist_ok=True)
(ROOT / 'results/memory-benchmark.json').write_text(json.dumps(report, indent=2) + '\n')
print(f'Report: {work / "report.json"}', flush=True)
