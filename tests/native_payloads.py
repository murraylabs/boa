#!/usr/bin/env python3
import json,pathlib,subprocess,sys,time,hashlib
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
rows=[]
for p in sorted((ROOT/'work').glob('calgary_*/A.B58')):
 data=p.read_bytes();a=parse_archive(data);m=a['members'][0];prefix=p.parent
 (prefix/'payload').write_bytes(data[m.payload_offset:m.payload_offset+m.packed_size])
 start=time.monotonic()
 proc=subprocess.run([str(ROOT/'native/boa-decoder'),str(prefix/'payload'),str(prefix/'native.out'),str(m.original_size),str(a['memory_mb']),*map(str,m.parameters)],capture_output=True,timeout=120)
 expected=(prefix/'INPUT').read_bytes();actual=(prefix/'native.out').read_bytes()
 ok=proc.returncode==0 and actual==expected
 row=dict(case=prefix.name,bytes=len(expected),native_seconds=time.monotonic()-start,returncode=proc.returncode,match=ok,stderr=proc.stderr.decode(errors='replace'),sha256=hashlib.sha256(actual).hexdigest())
 rows.append(row);print(json.dumps(row),flush=True)
 if not ok:break
(ROOT/'results/native-payloads.json').write_text(json.dumps(rows,indent=2)+'\n')
assert len(rows)==14 and all(x['match'] for x in rows)
