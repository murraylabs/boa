#!/usr/bin/env python3
"""Offline regressions for fresh-clone fetching and resumable publication."""
import hashlib,json,os,pathlib,shutil,subprocess,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='boa-release-tools-') as temporary:
    root=pathlib.Path(temporary)
    clone=root/'clone';(clone/'scripts').mkdir(parents=True);(clone/'evidence').mkdir()
    shutil.copy2(ROOT/'scripts/fetch.py',clone/'scripts/fetch.py')
    fixture=root/'fixture';fixture.write_bytes(b'checksum-pinned fixture')
    manifest=[dict(file='fixture.bin',url=fixture.as_uri(),sha256=hashlib.sha256(fixture.read_bytes()).hexdigest())]
    (clone/'evidence/downloads.json').write_text(json.dumps(manifest))
    assert not (clone/'downloads').exists()
    subprocess.run(['python3',str(clone/'scripts/fetch.py')],check=True,capture_output=True)
    assert (clone/'downloads/fixture.bin').read_bytes()==fixture.read_bytes()

    # Mock only the remote GH API boundary; exercise the real publication script.
    binpath=root/'bin';binpath.mkdir();remote=root/'remote';remote.mkdir()
    gh=binpath/'gh'
    gh.write_text('''#!/usr/bin/env python3
import os,pathlib,shutil,sys
r=pathlib.Path(os.environ['MOCK_REMOTE']);args=sys.argv[1:];command=args[1]
with (r/'calls').open('a') as log:log.write(command+'\\n')
if command=='view':
    if not (r/'exists').exists():sys.exit(1)
    if '--json' in args:
        print('\\n'.join(p.name for p in (r/'assets').iterdir()))
elif command=='create':
    (r/'exists').touch();(r/'assets').mkdir()
elif command=='upload':
    if os.environ.get('MOCK_FAIL_ONCE') and not (r/'failed').exists():
        (r/'failed').touch();sys.exit(1)
    source=pathlib.Path(args[3]);shutil.copy2(source,r/'assets'/source.name)
elif command=='download':
    name=args[args.index('--pattern')+1];destination=pathlib.Path(args[args.index('--dir')+1])
    shutil.copy2(r/'assets'/name,destination/name)
else:sys.exit(2)
''')
    gh.chmod(0o755)
    stage=root/'stage';stage.mkdir();(stage/'dist').mkdir();(stage/'RELEASE.txt').write_text('test release')
    environment=dict(os.environ,PATH=str(binpath)+os.pathsep+os.environ['PATH'],
                     MOCK_REMOTE=str(remote),MOCK_FAIL_ONCE='1',GH_REPO='test/boa',RELEASE_VERSION='v0.1.0-test')
    def publish():
        return subprocess.run(['bash',str(ROOT/'scripts/publish_release.sh')],cwd=stage,env=environment,capture_output=True)
    assert publish().returncode!=0  # Missing assets must never create a release.
    assert not (remote/'exists').exists()
    (stage/'dist/package.tar.gz').write_bytes(b'tested binary bytes')
    (stage/'dist/package.sha256').write_text('checksum')
    assert publish().returncode!=0  # Simulate partial publication.
    assert (remote/'exists').exists()
    assert publish().returncode==0
    uploads=(remote/'calls').read_text().splitlines().count('upload')
    assert publish().returncode==0  # Identical replay is a no-op.
    assert (remote/'calls').read_text().splitlines().count('upload')==uploads
    (stage/'dist/package.tar.gz').write_bytes(b'different rebuild')
    assert publish().returncode!=0
    assert (remote/'assets/package.tar.gz').read_bytes()==b'tested binary bytes'
print('Fresh-clone fetch, partial release retry, identical replay and immutable assets passed')
