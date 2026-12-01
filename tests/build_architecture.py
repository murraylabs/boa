#!/usr/bin/env python3
"""Check fresh defaults, remembered ABI and rebuilds after compiler flag changes."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='boa-build-') as directory:
    root = Path(directory)
    native = root / 'native'
    native.mkdir()
    for source in (ROOT / 'native').iterdir():
        if source.suffix in ('.c', '.h') or source.name == 'Makefile':
            shutil.copy2(source, native / source.name)
    if (ROOT / 'toolchain').exists():
        (root / 'toolchain').symlink_to(ROOT / 'toolchain', target_is_directory=True)
    (root / 'scripts').mkdir()
    (root / 'evidence').mkdir()
    shutil.copy2(ROOT / 'scripts/build_native.py', root / 'scripts/build_native.py')
    binaries = [native / name for name in ('boa', 'boa-encoder', 'boa-decoder')]

    def run(*command):
        result = subprocess.run(command, cwd=native, capture_output=True, text=True, timeout=120)
        assert result.returncode == 0, result.stdout + result.stderr

    def check(bits):
        assert all(path.read_bytes()[:5] == b'\x7fELF' + bytes([bits // 32]) for path in binaries)
        return [path.stat().st_mtime_ns for path in binaries]

    run('make')
    check(64)
    run('make', 'ARCH=32')
    previous = check(32)
    run('make')
    assert check(32) == previous, 'bare make rebuilt unchanged binaries'
    run('python3', str(root / 'scripts/build_native.py'))
    assert check(32) == previous, 'compatibility build helper changed the ABI or rebuilt'
    # Exercise the real test target without requiring downloaded oracle fixtures.
    (root / 'tests').mkdir()
    for name in ('native_cli.py', 'combined_cli.py', 'unified_decodes.py'):
        (root / 'tests' / name).write_text("from pathlib import Path\nassert Path('boa').read_bytes()[4] == 1\n")
    run('make', 'test')
    assert check(32) == previous, 'test target rebuilt unchanged binaries'
    run('make', 'ARCH=64')
    previous = check(64)
    run('make', 'CPPFLAGS=-DBOA_BUILD_REGRESSION=1')
    changed = check(64)
    assert all(a != b for a, b in zip(previous, changed)), 'changed flags did not rebuild'
    run('make', 'CPPFLAGS=-DBOA_BUILD_REGRESSION=1')
    assert check(64) == changed, 'unchanged flags rebuilt binaries'
print('Fresh default, remembered ABI, test/helper builds and compiler flag changes passed')
