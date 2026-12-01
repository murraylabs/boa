#!/usr/bin/env python3
"""Exercise the standalone C CLI; Python is only the test harness."""
import json, pathlib, subprocess, sys, tempfile, os
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
BIN=ROOT/'native/boa-decoder'
def run(archive,*args):
    return subprocess.run([str(BIN),str(archive),*map(str,args)],capture_output=True,timeout=120)
rows=[]
with tempfile.TemporaryDirectory(prefix='boa-c-test-') as temp:
    temp=pathlib.Path(temp)
    for archive in sorted((ROOT/'work').rglob('A.B58')):
        members=parse_archive(archive.read_bytes())['members']
        sources=[archive.parent/pathlib.PurePosixPath(m.name.replace('\\','/')) for m in members]
        if not all(p.exists() for p in sources):continue
        output=temp/str(len(rows))
        result=run(archive,'--output',output)
        assert result.returncode==0,(archive,result.stderr)
        for m,source in zip(members,sources):
            target=output/pathlib.PurePosixPath(m.name.replace('\\','/'))
            if m.method==3:assert target.is_dir();continue
            assert target.read_bytes()==source.read_bytes(),(archive,m.name)
            assert int(target.stat().st_mtime)==m.timestamp
        report=json.loads(result.stdout);report['archive']=str(archive.relative_to(ROOT));rows.append(report)
        checked=run(archive,'--test')
        assert checked.returncode==0,(archive,checked.stderr)
        assert json.loads(checked.stdout)['bytes']==report['bytes']
        print(report['archive'],'OK',flush=True)
    valid=(ROOT/'work/calgary_bib/A.B58').read_bytes()
    m=parse_archive(valid)['members'][0]
    bad_crc=bytearray(valid);bad_crc[7+len(m.name)+1+4+1+8]^=1
    for name,data in [('crc',bad_crc),('path',valid[:7]+b'../XX'+valid[12:]),('truncated',valid[:-2]),('terminator',valid[:-1])]:
        archive=temp/(name+'.b58');archive.write_bytes(data);output=temp/(name+'-out')
        assert run(archive,'--output',output).returncode!=0,name
        assert not output.exists(),name
        assert not list(temp.glob('.boa-stage-*')),name
    existing=temp/'existing';existing.mkdir();(existing/'keep').write_text('keep')
    assert run(ROOT/'work/calgary_bib/A.B58','--output',existing).returncode!=0
    assert (existing/'keep').read_text()=='keep'
    # A stored CP437 filename verifies encoding conversion without codec assumptions.
    import struct,zlib
    payload=b'native container test\n'
    header=b'BOA\x00\x3a\x00\x01'
    member=b'caf\x82.txt\0'+struct.pack('<IBIII',1234567890,0,len(payload),len(payload),zlib.crc32(payload))+b'\x03\x00\x20'+payload
    archive=temp/'unicode.b58';archive.write_bytes(header+member+b'\0')
    output=temp/'unicode'
    result=run(archive,'--output',output);assert result.returncode==0,result.stderr
    assert (output/'café.txt').read_bytes()==payload
    archive.write_bytes(header+member+member+b'\0')
    assert run(archive,'--output',temp/'duplicate').returncode!=0
    assert not (temp/'duplicate').exists()
    assert not list(temp.glob('.boa-stage-*'))
(ROOT/'results/native-cli.json').write_text(json.dumps(rows,indent=2)+'\n')
print(f'{len(rows)} archives / {sum(r["members"] for r in rows)} members byte-exact; test mode, timestamps, CP437, and failure checks passed')
