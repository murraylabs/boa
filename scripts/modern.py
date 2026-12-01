#!/usr/bin/env python3
"""Compare installed mainstream codecs, independent files, verified round trips."""
import hashlib,json,pathlib,subprocess,time
from benchmark import ROOT,CALGARY
codecs={'gzip-9':(['gzip','-9','-n','-c'],['gzip','-d','-c']),
        'bzip2-9':(['bzip2','-9','-c'],['bzip2','-d','-c']),
        'xz-9e':(['xz','-9e','-T1','-c'],['xz','-d','-c']),
        'zstd-19':(['zstd','-19','-T1','-q','-c'],['zstd','-d','-q','-c'])}
versions={}
for name,c in codecs.items():
    v=subprocess.run([c[0][0],'--version'],capture_output=True,text=True,timeout=10)
    versions[name]=(v.stdout+v.stderr).strip()
(ROOT/'results/modern-versions.json').write_text(json.dumps(versions,indent=2)+'\n')
with (ROOT/'results/modern.jsonl').open('w') as out:
 for name in CALGARY:
  data=(ROOT/'corpus/calgary'/name).read_bytes()
  for codec,(enc,dec) in codecs.items():
   start=time.monotonic();packed=subprocess.run(enc,input=data,capture_output=True,check=True,timeout=120).stdout; elapsed=time.monotonic()-start
   decoded=subprocess.run(dec,input=packed,capture_output=True,check=True,timeout=120).stdout
   assert decoded==data,(codec,name)
   row=dict(case=name,codec=codec,input_bytes=len(data),input_sha256=hashlib.sha256(data).hexdigest(),archive_bytes=len(packed),compression_seconds=elapsed,roundtrip=True,command=enc)
   out.write(json.dumps(row)+'\n');out.flush()
print('All mainstream codec round trips verified.')
