#!/usr/bin/env python3
"""Run the unified archive parser/extractor against all retained A.B58 fixtures."""
import pathlib,sys,subprocess,tempfile,json
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
rows=[]
for path in sorted((ROOT/'work').rglob('A.B58')):
    members=parse_archive(path.read_bytes())['members']
    sources=[path.parent/pathlib.PurePosixPath(m.name.replace('\\','/')) for m in members]
    if not all(p.exists() for p in sources):continue
    with tempfile.TemporaryDirectory(prefix='boa-unified-') as temporary:
        output=pathlib.Path(temporary)/'out'
        result=subprocess.run([str(ROOT/'native/boa'),'-x',str(path),'--output',str(output)],capture_output=True,timeout=120)
        assert result.returncode==0,(path,result.stderr)
        for member,source in zip(members,sources):
            target=output/pathlib.PurePosixPath(member.name.replace('\\','/'))
            if member.method==3:assert target.is_dir()
            else:assert target.read_bytes()==source.read_bytes(),(path,member.name)
        rows.append(dict(archive=str(path.relative_to(ROOT)),members=len(members),byte_exact=True))
(ROOT/'results/unified-decodes.json').write_text(json.dumps(rows,indent=2)+'\n')
print(f'Unified parser/extractor: {len(rows)} archives / {sum(r["members"] for r in rows)} members byte-exact')
