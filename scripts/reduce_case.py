#!/usr/bin/env python3
"""Bounded half-splitting search for a short input retaining BOA's size advantage.
This is a heuristic, not a proof of minimality or a mechanism identification.
"""
import argparse,json,pathlib
from benchmark import ROOT,run_case
p=argparse.ArgumentParser();p.add_argument('input',type=pathlib.Path)
p.add_argument('--prefix',type=int,default=16384);p.add_argument('--minimum',type=int,default=1024)
a=p.parse_args()
if a.prefix<1 or a.minimum<1: p.error('sizes must be positive')
data=a.input.read_bytes()[:a.prefix]
log=ROOT/'results/reduction.jsonl'; candidate=ROOT/'probes/reduce.tmp';best=ROOT/'results/reduced.bin'
# Remove a previous generated result so failure cannot masquerade as a success.
best.unlink(missing_ok=True)
step=0
with log.open('w') as out:
    while len(data)>=a.minimum:
        candidate.write_bytes(data)
        row=run_case(candidate,f'reduce{step:03d}',120)
        out.write(json.dumps(row)+'\n');out.flush();print(json.dumps(row),flush=True)
        if row['boa_advantage_bytes']<=0: break
        best.write_bytes(data)
        data=data[:len(data)//2];step+=1
candidate.unlink(missing_ok=True)
print('Best positive prefix:',best.stat().st_size if best.exists() else 'none')
