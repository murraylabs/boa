#!/usr/bin/env python3
"""Validate reconstructed container fields against BOA-produced artifacts."""
import json,pathlib,sys,zlib
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive,decode_stored
count=stored=0
for path in sorted((ROOT/'work').rglob('A.B58')):
    data=path.read_bytes();parsed=parse_archive(data)
    for member in parsed['members']:
        source=path.parent/member.name
        if not source.exists(): continue
        if member.method==3:
            assert source.is_dir() and member.original_size==0 and member.crc32==0
            count+=1
            continue
        original=source.read_bytes()
        assert len(original)==member.original_size,(path,'length')
        assert zlib.crc32(original)==member.crc32,(path,'CRC field')
        if member.method==0:
            assert decode_stored(data,member)==original
            if original:
                damaged=bytearray(data);damaged[member.payload_offset]^=1
                try:decode_stored(damaged,member)
                except ValueError:pass
                else:raise AssertionError('undetected stored payload corruption')
            stored+=1
        count+=1
# Ensure malformed framing and truncated payloads are rejected.
valid=(ROOT/'work/calgary_bib/A.B58').read_bytes()
for invalid in (b'',valid[:4],valid[:7],valid[:20],valid[:-2],b'BAD'+valid[3:]):
    try:parse_archive(invalid)
    except ValueError:pass
    else:raise AssertionError('malformed input accepted')
result=dict(member_metadata_checks=count,stored_decodes=stored,malformed_inputs_rejected=6)
(ROOT/'results/container-checks.json').write_text(json.dumps(result,indent=2)+'\n');print(result)
