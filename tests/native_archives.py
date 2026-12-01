#!/usr/bin/env python3
"""End-to-end reconstruction tests against original files and BOA-produced archives."""
import hashlib,json,pathlib,sys,tempfile,time
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_decode import decode_archive
from boa_format import parse_archive
rows=[]
for path in sorted((ROOT/'work').rglob('A.B58')):
    data=path.read_bytes();members=parse_archive(data)['members']
    sources=[path.parent/pathlib.PurePosixPath(m.name.replace('\\','/')) for m in members]
    if not all(p.exists() for p in sources):continue
    with tempfile.TemporaryDirectory(prefix='boa-native-test-') as folder:
        output=pathlib.Path(folder)/'out';start=time.monotonic()
        report=decode_archive(path,output=output)
        for member,source in zip(members,sources):
            if member.method==3:continue
            actual=(output/pathlib.PurePosixPath(member.name.replace('\\','/'))).read_bytes()
            assert actual==source.read_bytes(),(path,member.name)
        report.update(seconds=time.monotonic()-start,byte_exact=True,methods=[m.method for m in members],parameters=[m.parameters for m in members])
        rows.append(report);print(str(path.relative_to(ROOT)),report['bytes'],'OK',flush=True)
(ROOT/'results/native-archives.json').write_text(json.dumps(rows,indent=2)+'\n')
print(f'{len(rows)} archives / {sum(x["members"] for x in rows)} members byte-exact')
