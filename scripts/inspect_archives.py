#!/usr/bin/env python3
"""Validate observed fields in this lab's fixed-name, single-file BOA archives.
Not a general BOA parser: solid/multi-file archives and payload boundaries are unproven.
"""
import json,pathlib,struct,zlib
root=pathlib.Path(__file__).resolve().parents[1]
rows=[]
for folder in sorted((root/'work').glob('*')):
    archive=folder/'A.B58'; source=folder/'INPUT'
    if not archive.exists() or not source.exists(): continue
    a=archive.read_bytes();data=source.read_bytes()
    if len(a)<34 or a[:13]!=b'BOA\x00:\x00\x0fINPUT\x00': continue
    original,packed,crc=struct.unpack_from('<III',a,18)
    # Exclude partial outputs from interrupted runs.
    if original!=len(data) or crc!=zlib.crc32(data) or len(a)-packed!=34: continue
    rows.append(dict(case=folder.name,original_bytes=original,reported_payload_bytes=packed,
                     archive_bytes=len(a),framing_bytes=len(a)-packed,crc32=f'{crc:08x}',
                     timestamp_candidate=struct.unpack_from('<I',a,13)[0],
                     trailing_byte=a[-1]))
(root/'evidence/archive-fields.json').write_text(json.dumps(rows,indent=2)+'\n')
print(f'Validated length, CRC32 and total framing on {len(rows)} completed archives')
