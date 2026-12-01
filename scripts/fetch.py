#!/usr/bin/env python3
"""Re-fetch pinned research inputs, checking their recorded SHA-256."""
import hashlib,json,pathlib,urllib.request
root=pathlib.Path(__file__).resolve().parents[1]
(root/'downloads').mkdir(parents=True, exist_ok=True)
for item in json.loads((root/'evidence/downloads.json').read_text()):
    target=root/'downloads'/item['file']
    if target.exists(): data=target.read_bytes()
    else: data=urllib.request.urlopen(item['url'],timeout=60).read()
    if hashlib.sha256(data).hexdigest()!=item['sha256']: raise SystemExit(f'Hash mismatch: {target}')
    target.write_bytes(data)
    print('verified',item['file'])
