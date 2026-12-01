#!/usr/bin/env python3
"""Validate C-produced archives with native and original BOA 0.58b decoders.

Python only orchestrates tests. Encoding and native decoding are entirely C.
Every run keeps its archives, original decoder logs, and comparison results.
"""
import hashlib,json,os,pathlib,random,shutil,subprocess,tempfile,time
ROOT=pathlib.Path(__file__).resolve().parents[1]
work=pathlib.Path(tempfile.mkdtemp(prefix='encoder-',dir=ROOT/'work'))
for name in ['BOA.EXE','CWSDPMI.EXE']:
    shutil.copy2(ROOT/'vendor/boa058'/name,work/name)
cases=[]
for path in sorted((ROOT/'corpus/calgary').iterdir()):
    if path.is_file():cases.append((f'calgary_{path.name}',15,True,{'INPUT':path.read_bytes()}))
rng=random.Random(580058)
for size in [0,1,2,20,21,22,255,256,257,11424,11425,22848]:
    cases.append((f'run_{size}',1,True,{'INPUT':b'A'*size}))
cases += [
    ('all_bytes',1,True,{'INPUT':bytes(range(256))*100}),
    ('random',1,True,{'INPUT':rng.randbytes(70000)}),
    ('pressure',1,True,{'INPUT':bytes(rng.randrange(32)+65 for _ in range(250000))}),
    ('long_matches',1,True,{'INPUT':(rng.randbytes(600)+b'hello BOA\n')*350}),
    ('mixed_runs',2,True,{'INPUT':b''.join(bytes([i%251])*((i*17)%600+1) for i in range(1200))}),
    ('stored',1,False,{'INPUT':rng.randbytes(8192)}),
    ('multiple',4,False,{'FIRST':b'first member\n'*3000,'SECOND':b'other member\n'*4000,'EMPTY':b''}),
]
rows=[]
commands=['@echo off']
for index,(label,memory,force,files) in enumerate(cases):
    case=work/f'C{index:03d}';case.mkdir()
    for name,data in files.items():(case/name).write_bytes(data)
    archive=case/'A.B58'
    command=[str(ROOT/'native/boa-encoder'),'-m',str(memory)]
    if force:command+=['--force-compress']
    command += [str(archive)]+[str(case/name) for name in files]
    start=time.monotonic()
    encoded=subprocess.run(command,capture_output=True,timeout=120)
    (case/'ENCODE.LOG').write_bytes(encoded.stderr)
    assert encoded.returncode==0,(label,encoded.stderr)
    seconds=time.monotonic()-start
    with tempfile.TemporaryDirectory(prefix='boa-encode-check-') as temporary:
        native_output=pathlib.Path(temporary)/'out'
        decoded=subprocess.run([str(ROOT/'native/boa-decoder'),str(archive),'--output',str(native_output)],capture_output=True,timeout=120)
        assert decoded.returncode==0,(label,decoded.stderr)
        for name,data in files.items():assert (native_output/name).read_bytes()==data,label
    (case/'OUT').mkdir()
    commands += [f'cd C{index:03d}', 'cd OUT', '..\\..\\BOA -e ..\\A.B58 > DECODE.LOG','cd ..','cd ..']
    rows.append(dict(case=label,directory=case.name,memory_mb=memory,forced_compression=force,
                     input_bytes=sum(map(len,files.values())),archive_bytes=archive.stat().st_size,
                     encode_seconds=seconds,native_exact=True,
                     archive_sha256=hashlib.sha256(archive.read_bytes()).hexdigest()))
    print(label,'native exact',flush=True)
commands+=['exit']
(work/'RUN.BAT').write_bytes(('\r\n'.join(commands)+'\r\n').encode())
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
print('Running original BOA decoder:',work,flush=True)
with (work/'EMULATOR.LOG').open('wb') as log:
    subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','RUN.BAT'],env=env,stdout=log,stderr=log,check=True,timeout=300)
for row,(_,_,_,files) in zip(rows,cases):
    case=work/row['directory']
    for name,data in files.items():
        output=case/'OUT'/name
        assert output.exists(),(row['case'],(case/'OUT/DECODE.LOG').read_text(errors='replace'))
        assert output.read_bytes()==data,(row['case'],name,'original BOA mismatch')
    row['original_exact']=True
    print(row['case'],'original BOA exact',flush=True)
# Ordinary errors must not replace existing files or leave partial archives.
with tempfile.TemporaryDirectory(prefix='boa-encoder-errors-') as temporary:
    folder=pathlib.Path(temporary)
    source=folder/'INPUT';source.write_bytes(b'hello')
    existing=folder/'existing.b58';existing.write_bytes(b'keep')
    failures=[([str(existing),str(source)],existing),
              (['-m','8193',str(folder/'invalid.b58'),str(source)],folder/'invalid.b58'),
              ([str(folder/'missing.b58'),str(folder/'absent')],folder/'missing.b58'),
              ([str(folder/'duplicate.b58'),str(source),str(source)],folder/'duplicate.b58')]
    for args,destination in failures:
        result=subprocess.run([str(ROOT/'native/boa-encoder'),*args],capture_output=True)
        assert result.returncode!=0,(args,result.stderr)
        if destination==existing:assert destination.read_bytes()==b'keep'
        else:assert not destination.exists(),destination
report=dict(work_directory=str(work),original_executable_sha256=hashlib.sha256((work/'BOA.EXE').read_bytes()).hexdigest(),archives=len(rows),members=sum(len(c[3]) for c in cases),results=rows)
(ROOT/'results/encoder-compat.json').write_text(json.dumps(report,indent=2)+'\n')
print(f'{len(rows)} archives passed both decoders; artifacts: {work}',flush=True)
