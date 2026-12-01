#!/usr/bin/env python3
"""Compare full archives and round trips at equal model budgets on a wiki prefix."""
import argparse, hashlib, json, pathlib, subprocess, time
ROOT=pathlib.Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--bytes',type=int,default=10000000)
p.add_argument('--memory',type=int,default=64)
a=p.parse_args()
root=ROOT/'work'/f'copy-benchmark-{a.bytes}-{time.time_ns()}';root.mkdir()
source=root/'WIKI'
with (ROOT/'corpus/enwik9').open('rb') as f: source.write_bytes(f.read(a.bytes))
assert source.stat().st_size==a.bytes
expected=hashlib.sha256(source.read_bytes()).hexdigest()
boa=str(ROOT/'native/boa')
rows=[]
for mode in ('plain','off','on'):
    archive=root/(mode+'.b58' if mode=='plain' else mode+'.bxm')
    output=root/(mode+'-decoded')
    commands=([boa,'-a',f'-m{a.memory}','--force-compress',str(archive),source.name],
              [boa,'-x',str(archive),'--output',str(output)]) if mode=='plain' else (
              [boa,'--experimental-copy','encode',str(a.memory),str(source),str(archive),mode],
              [boa,'--experimental-copy','decode',str(a.memory),str(archive),str(output),mode])
    row={'mode':mode,'model_budget_mib':a.memory}
    for action,command in zip(('encode','decode'),commands):
        metrics=root/'time.txt'
        with (root/f'{mode}-{action}.log').open('w') as log:
            subprocess.run(['/usr/bin/time','-f','%e %M','-o',str(metrics),*command],cwd=root,stdout=log,stderr=log,check=True)
        elapsed,rss=metrics.read_text().split()
        row[action+'_seconds']=float(elapsed);row[action+'_rss_kib']=int(rss)
    decoded=output/source.name if mode=='plain' else output
    assert hashlib.sha256(decoded.read_bytes()).hexdigest()==expected
    row.update(archive_bytes=archive.stat().st_size,round_trip=True)
    rows.append(row);print(json.dumps(row),flush=True)
report={'input_bytes':a.bytes,'input_sha256':expected,'results':rows,'directory':str(root)}
(ROOT/'results'/f'copy-benchmark-{a.bytes}.json').write_text(json.dumps(report,indent=2)+'\n')
