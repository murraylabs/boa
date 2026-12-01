#!/usr/bin/env python3
"""Regression cases for PR #3: signed transforms, lazy resets and order -1 escape."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--boa', type=Path, default=ROOT / 'native/boa')
parser.add_argument('--decoder', type=Path, default=ROOT / 'native/boa-decoder')
parser.add_argument('--core', type=Path, required=True)
args = parser.parse_args()
boa, decoder, core = (p.resolve() for p in (args.boa, args.decoder, args.core))

with tempfile.TemporaryDirectory(prefix='boa-review-') as directory:
    work = Path(directory)

    def run(program, *arguments, success=True):
        result = subprocess.run([str(program), *map(str, arguments)], cwd=work,
                                capture_output=True, timeout=60)
        assert (result.returncode == 0) == success, (arguments, result.returncode, result.stderr)
        assert b'runtime error:' not in result.stderr and b'AddressSanitizer' not in result.stderr
        return result

    escape = work / 'escape'
    run(core, escape)
    content = bytes(range(256)) * 157  # crosses a transform chunk boundary
    source = work / 'INPUT'
    source.write_bytes(content)
    archive = work / 'input.b58'
    run(boa, '-a', '-m15', '--force-compress', archive, source)
    data = archive.read_bytes()
    record = data.index(b'\0', 7) + 1
    original, packed, crc = struct.unpack_from('<III', data, record + 5)
    attributes = record + 17
    start = attributes + data[attributes]
    payload = work / 'payload'
    payload.write_bytes(data[start:start + packed])
    for filter_value, stride in [(0, -1), (-1, 1), (-1, -1), (-2147483648, -2147483648),
                                 (2147483647, 2147483647)]:
        output = work / 'raw-output'
        run(decoder, payload, output, original, 15, filter_value, stride)
        assert output.read_bytes() == content
        job = work / 'job'
        job.write_bytes(struct.pack('<9I', 0x31414f42, 15, 1, original, packed, 1,
                                    filter_value & 0xffffffff, stride & 0xffffffff, crc) + payload.read_bytes())
        run(decoder, '--batch', job, output)
        assert output.read_bytes() == content
    rejected = run(decoder, escape, work / 'escape-output', 1, 1, 0, 1, success=False)
    assert b'excluded from every context' in rejected.stderr

    # Forty tiny compressed members must not dirty a 1.43 GB predecessor table.
    names = []
    for i in range(40):
        name = f'T{i:02d}'
        (work / name).write_bytes(b'tiny adaptive member\n' if i % 2 else b'')
        names.append(name)
    memory = 8192 if boa.read_bytes()[4] == 2 else 1024
    tiny = work / 'tiny.b58'
    timing = work / 'rss'
    measurements = {}
    for label, command in [('encode', ['-a', f'-m{memory}', '--force-compress', tiny, *names]),
                           ('decode', ['-t', tiny])]:
        run('/usr/bin/time', '-f', '%M', '-o', timing, boa, *command)
        rss = int(timing.read_text())
        assert rss < 128 * 1024, (label, 'tiny archive touched large model capacity', rss)
        measurements[label + '_peak_rss_kib'] = rss
    print(json.dumps(measurements))
print('Signed raw/batch transforms, unsupported escape and many-member memory regressions passed')
