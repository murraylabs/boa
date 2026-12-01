#!/usr/bin/env python3
"""Package the tested Linux/x86-64 executable with its exact C sources and notes."""
import argparse, hashlib, json, pathlib, re, subprocess, tarfile, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--version', required=True)
args = parser.parse_args()
if not re.fullmatch(r'v[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?', args.version):
    parser.error('version must be a safe vMAJOR.MINOR.PATCH tag')
name = f'boa-{args.version}-linux-x86_64'
output = ROOT/'dist'; output.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='boa-package-') as temporary:
    stage = pathlib.Path(temporary)/name; stage.mkdir()
    binary = ROOT/'native/boa'
    header = binary.read_bytes()[:20]
    if header[:5] != b'\x7fELF\x02' or header[18:20] != b'\x3e\x00':
        raise SystemExit('Expected a 64-bit x86 ELF executable')
    target = stage/'boa'; target.write_bytes(binary.read_bytes()); target.chmod(0o755)
    source = stage/'native'; source.mkdir()
    for path in sorted((ROOT/'native').iterdir()):
        if path.suffix in ['.c', '.h', '.md'] or path.name in ['Makefile', 'function-map.json']:
            (source/path.name).write_bytes(path.read_bytes())
    (stage/'RELEASE.txt').write_bytes((ROOT/'RELEASE.txt').read_bytes())
    (stage/'PROVENANCE.txt').write_bytes((ROOT/'PROVENANCE.txt').read_bytes())
    # Record the actual runtime dependency report, not a claim of portability.
    dependencies = subprocess.run(['ldd', str(binary)], check=True, capture_output=True, text=True).stdout
    versions = subprocess.run(['readelf', '--version-info', str(binary)], check=True, capture_output=True, text=True).stdout
    (stage/'DEPENDENCIES.txt').write_text(dependencies+'\n'+versions)
    files = {str(p.relative_to(stage)): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in sorted(stage.rglob('*')) if p.is_file()}
    (stage/'MANIFEST.json').write_text(json.dumps(dict(version=args.version, platform='linux-x86_64', files=files), indent=2)+'\n')
    package = output/(name+'.tar.gz')
    with tarfile.open(package, 'w:gz') as archive:
        archive.add(stage, arcname=name)
    checksum = hashlib.sha256(package.read_bytes()).hexdigest()
    (output/(name+'.sha256')).write_text(f'{checksum}  {package.name}\n')
    print(package)
