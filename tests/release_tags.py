#!/usr/bin/env python3
"""Exercise release tag binding against a real local Git remote, without GitHub."""
import os
from pathlib import Path
import subprocess
import tempfile

SCRIPT = Path(__file__).resolve().parents[1] / 'scripts/prepare_release_tag.sh'

with tempfile.TemporaryDirectory(prefix='boa-tag-test-') as temporary:
    root = Path(temporary)
    remote = root / 'remote.git'
    checkout = root / 'checkout'
    checkout.mkdir()

    def git(*args):
        return subprocess.check_output(['git', *args], cwd=checkout, stderr=subprocess.DEVNULL, text=True).strip()

    git('init', '--bare', str(remote))
    git('init', '-b', 'main')
    git('config', 'user.email', 'test@example.invalid')
    git('config', 'user.name', 'Test')
    git('commit', '--allow-empty', '-m', 'first')
    first = git('rev-parse', 'HEAD')
    git('remote', 'add', 'origin', str(remote))
    git('push', 'origin', 'main')
    binaries = root / 'bin'
    binaries.mkdir()
    # Only replace the GitHub API call that creates a ref.
    mock = binaries / 'gh'
    mock.write_text('''#!/usr/bin/env python3
import os, subprocess, sys
args = sys.argv[1:]
assert args[:3] == ['api', '--method', 'POST']
fields = dict(arg.split('=', 1) for arg in args if '=' in arg)
subprocess.run(['git', '--git-dir', os.environ['TEST_REMOTE'], 'update-ref',
                fields['ref'], fields['sha']], check=True)
''')
    mock.chmod(0o755)
    environment = dict(os.environ, PATH=str(binaries) + os.pathsep + os.environ['PATH'],
                       TEST_REMOTE=str(remote), GH_REPO='test/boa', RELEASE_COMMIT=first,
                       RELEASE_VERSION='v0.1.0-test')

    def prepare():
        return subprocess.run(['bash', str(SCRIPT)], cwd=checkout, env=environment,
                              capture_output=True).returncode

    assert prepare() == 0  # Create missing tag.
    assert prepare() == 0  # Matching tag is safe to reuse.
    git('commit', '--allow-empty', '-m', 'second')
    second = git('rev-parse', 'HEAD')
    environment['RELEASE_COMMIT'] = second
    assert prepare() != 0  # Commit not yet on remote main.
    git('push', 'origin', 'main')
    assert prepare() != 0  # Existing tag cannot move to second commit.
    environment['RELEASE_VERSION'] = 'v0.2.0-test'
    git('tag', '-a', 'v0.2.0-test', '-m', 'annotated', second)
    git('push', 'origin', 'v0.2.0-test')
    assert prepare() == 0  # Annotated tags resolve to their commit.
    environment['RELEASE_VERSION'] = '../invalid'
    assert prepare() != 0
print('Tag creation, replay, main ancestry, mismatch, annotated tag and invalid version passed')
