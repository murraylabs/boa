#!/usr/bin/env python3
import json,pathlib
r=pathlib.Path(__file__).resolve().parents[1]
lines=['Measured BOA / PPMZ results','===========================','',
       'Full archive bytes, including each format\'s framing. Positive delta favours BOA.',
       'Only paired byte-exact round trips enter totals. Emulator timings are not native benchmarks.','']
for suite in ('calgary','probes'):
    p=r/'results'/f'{suite}.jsonl'
    rows=[json.loads(line) for line in p.read_text().splitlines()] if p.exists() else []
    good=[v for v in rows if 'error' not in v]
    lines += [suite.upper(), 'case                         input      BOA     PPMZ    delta']
    for v in rows:
        if 'error' in v: lines.append(f"{v['case']}: FAILED / TIMEOUT — see JSONL and work logs"); continue
        lines.append(f"{v['case']:27} {v['input_bytes']:8} {v['boa']['archive_bytes']:8} {v['ppmz']['archive_bytes']:8} {v['boa_advantage_bytes']:8}")
    lines.append(f'Paired verified cases: {len(good)}; failures: {len(rows)-len(good)}')
    if good:
        a=sum(v['boa']['archive_bytes'] for v in good); b=sum(v['ppmz']['archive_bytes'] for v in good)
        lines += [f'Total BOA={a}, PPMZ={b}, delta={b-a}',
                  'Largest absolute BOA advantage: '+max(good,key=lambda v:v['boa_advantage_bytes'])['case']]
    lines.append('')
(r/'results/SUMMARY.txt').write_text('\n'.join(lines)+'\n')
print('\n'.join(lines))
