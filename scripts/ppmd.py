#!/usr/bin/env python3
import hashlib,json,os,pathlib,subprocess,tempfile
from benchmark import ROOT,CALGARY
with (ROOT/'results/ppmd.jsonl').open('w') as out:
 for name in CALGARY:
  data=(ROOT/'corpus/calgary'/name).read_bytes()
  with tempfile.TemporaryDirectory(prefix='boa-ppmd-') as directory:
   d=pathlib.Path(directory);(d/'INPUT').write_bytes(data);os.utime(d/'INPUT',(946684800,946684800))
   cmd=['7z','a','-t7z','-m0=PPMd','-mmem=64m','-mo=8','-mmt=1','a.7z','INPUT']
   result=subprocess.run(cmd,cwd=d,capture_output=True,check=True,timeout=60)
   decoded=subprocess.run(['7z','x','-so','a.7z'],cwd=d,capture_output=True,check=True,timeout=60).stdout
   assert decoded==data
   row=dict(case=name,codec='7z-PPMd-o8-64MiB',input_bytes=len(data),archive_bytes=(d/'a.7z').stat().st_size,roundtrip=True,command=cmd,input_sha256=hashlib.sha256(data).hexdigest())
   out.write(json.dumps(row)+'\n');out.flush()
print('PPMd round trips verified')
