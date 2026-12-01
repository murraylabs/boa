#!/usr/bin/env python3
"""Deterministic probes; length-matched controls avoid attributing size to mechanism."""
import pathlib, random
root=pathlib.Path(__file__).resolve().parents[1]/'probes'
r=random.Random(58091)
probes={'repeat':b'the cat sat on the mat\n'*1000,
        'random':bytes(r.randrange(256) for _ in range(23000)),
        'alphabet':bytes(range(256))*90,
        'zeros':bytes(23000)}
# Fixed-width records: long histories sometimes conflict with the common short suffix.
for conflicts in (0,1,4,16,64):
    records=[]
    for i in range(1024):
        prefix=f'{i%64:04x}'.encode()
        tail=b'Y' if i%64<conflicts else b'X'
        records.append(prefix+b'context'+tail+b'\n')
    probes[f'conf{conflicts:02d}']=b''.join(records)
for name,data in probes.items(): (root/f'{name}.bin').write_bytes(data)
