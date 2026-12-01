#!/usr/bin/env python3
"""Fetch only checksum-pinned BOA/Calgary inputs needed by CI."""
import argparse, hashlib, json, pathlib, shutil, subprocess, urllib.request, zipfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--offline', action='store_true')
args = parser.parse_args()
for directory in ['downloads', 'work', 'results', 'evidence', 'vendor/boa058', 'corpus/calgary']:
    (ROOT/directory).mkdir(parents=True, exist_ok=True)
manifest = json.loads((ROOT/'evidence/downloads.json').read_text())
for filename, destination in [('boa058.zip', 'vendor/boa058'), ('calgary.zip', 'corpus/calgary')]:
    item = next(entry for entry in manifest if entry['file'] == filename)
    path = ROOT/'downloads'/filename
    if not path.exists():
        if args.offline:
            raise SystemExit(f'Offline input missing: {filename}')
        with urllib.request.urlopen(item['url'], timeout=60) as source:
            path.write_bytes(source.read())
    if hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
        raise SystemExit(f'Checksum mismatch: {filename}')
    with zipfile.ZipFile(path) as archive:
        for member in archive.infolist():
            name = pathlib.PurePosixPath(member.filename)
            if name.is_absolute() or '..' in name.parts or '\\' in member.filename:
                raise SystemExit('Unsafe fixture archive pathname')
        if filename == 'calgary.zip':
            # The distribution uses uppercase names; the research harness uses
            # lowercase corpus names. Normalize explicitly on case-sensitive CI.
            for member in archive.infolist():
                if not member.is_dir():
                    (ROOT/destination/pathlib.PurePosixPath(member.filename).name.lower()).write_bytes(archive.read(member))
        else:
            archive.extractall(ROOT/destination)
# Existing research tests use this location for the emulator. In CI this link
# points at the distribution's DOSBox; no emulator binaries are committed.
dosbox = ROOT/'vendor/runtime/usr/bin/dosbox'
if not dosbox.exists():
    system = shutil.which('dosbox')
    if not system:
        raise SystemExit('Install DOSBox before preparing CI')
    dosbox.parent.mkdir(parents=True, exist_ok=True)
    dosbox.symlink_to(system)
# A deterministic native-produced fixture supplies the corruption/path tests.
fixture = ROOT/'work/calgary_bib'
if not (fixture/'A.B58').exists():
    fixture.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROOT/'corpus/calgary/bib', fixture/'INPUT')
    subprocess.run([str(ROOT/'native/boa-encoder'), str(fixture/'A.B58'), str(fixture/'INPUT')], check=True)
print('Pinned original BOA distribution and Calgary fixtures ready')
