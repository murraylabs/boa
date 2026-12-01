#!/usr/bin/env python3
"""Verify the x86-64 release package and reject an incorrectly labelled ELF."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--binary', type=Path, default=ROOT / 'native/boa')
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix='boa-package-test-') as directory:
    root = Path(directory)
    (root / 'scripts').mkdir()
    shutil.copy2(ROOT / 'scripts/package_release.py', root / 'scripts/package_release.py')
    (root / 'native').mkdir()
    for source in (ROOT / 'native').iterdir():
        if source.suffix in ('.c', '.h', '.md') or source.name in ('Makefile', 'function-map.json'):
            shutil.copy2(source, root / 'native' / source.name)
    binary = root / 'native/boa'
    shutil.copy2(args.binary, binary)
    for name in ('RELEASE.txt', 'PROVENANCE.txt'):
        shutil.copy2(ROOT / name, root / name)
    command = ['python3', str(root / 'scripts/package_release.py'), '--version', 'v0.2.0-test']
    subprocess.run(command, check=True, capture_output=True)
    name = 'boa-v0.2.0-test-linux-x86_64'
    package = root / 'dist' / (name + '.tar.gz')
    assert (root / 'dist' / (name + '.sha256')).read_text() == hashlib.sha256(package.read_bytes()).hexdigest() + '  ' + package.name + '\n'
    with tarfile.open(package) as archive:
        manifest = json.load(archive.extractfile(name + '/MANIFEST.json'))
        assert manifest['platform'] == 'linux-x86_64'
        assert archive.extractfile(name + '/boa').read() == binary.read_bytes()
        assert archive.getmember(name + '/boa').mode & 0o111 == 0o111
        for path, digest in manifest['files'].items():
            assert hashlib.sha256(archive.extractfile(name + '/' + path).read()).hexdigest() == digest
    # Reject wrong ELF class and wrong machine independently before packaging.
    original = binary.read_bytes()
    for offset, replacement in [(4, b'\x01'), (18, b'\x03\x00')]:
        data = bytearray(original)
        data[offset:offset + len(replacement)] = replacement
        binary.write_bytes(data)
        result = subprocess.run(command, capture_output=True)
        assert result.returncode != 0 and b'Expected a 64-bit x86 ELF' in result.stderr
print('Release ELF architecture, package bytes, executable mode and manifest/checksums passed')
