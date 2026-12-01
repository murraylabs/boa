#!/usr/bin/env python3
"""Check failed validation never publishes extracted files."""
import pathlib,sys,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_decode import decode_archive
from boa_format import parse_archive
valid=(ROOT/'work/calgary_bib/A.B58').read_bytes();m=parse_archive(valid)['members'][0]
crc_offset=7+len(m.name)+1+4+1+8
bad_crc=bytearray(valid);bad_crc[crc_offset]^=1
# Keep the NUL and header aligned by replacing all five filename bytes.
bad_path=valid[:7]+b'../XX'+valid[12:]
with tempfile.TemporaryDirectory() as temp:
    d=pathlib.Path(temp)
    for name,data in [('crc',bad_crc),('path',bad_path),('truncated',valid[:-2])]:
        archive=d/(name+'.b58');archive.write_bytes(data);output=d/(name+'-out')
        try:decode_archive(archive,output=output)
        except ValueError:pass
        else:raise AssertionError(name+' accepted')
        assert not output.exists(),name+' published output'
    existing=d/'existing';existing.mkdir();(existing/'keep').write_text('keep')
    try:decode_archive(ROOT/'work/calgary_bib/A.B58',output=existing)
    except ValueError:pass
    else:raise AssertionError('existing directory accepted')
    assert (existing/'keep').read_text()=='keep'
print('CRC, path, truncation and existing-output checks passed')
