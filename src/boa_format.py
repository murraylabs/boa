"""BOA 0.58b container reader reconstructed from 0x2dd0, 0x30f0, 0xb3b4.

Lists members and isolates payloads. Does not decode compressed members.
No filesystem extraction: stored paths are returned only as metadata.
"""
from dataclasses import dataclass, asdict
import argparse,json,pathlib,struct,zlib

@dataclass
class Member:
    name: str
    timestamp: int
    method: int
    parameters: tuple
    original_size: int
    packed_size: int
    crc32: int
    attributes_hex: str
    payload_offset: int


def parse_archive(data):
    if len(data)<8 or data[:5]!=b'BOA\x00\x3a':
        raise ValueError('not a BOA 0.58b archive')
    solid,memory=data[5:7]
    if not 1<=memory<=15: raise ValueError('invalid memory setting')
    pos=7;members=[]
    def take(n):
        nonlocal pos
        if n<0 or pos+n>len(data):raise ValueError('truncated archive')
        chunk=data[pos:pos+n];pos+=n;return chunk
    while True:
        if pos>=len(data):raise ValueError('missing archive terminator')
        if data[pos]==0:
            pos+=1
            break
        end=data.find(b'\0',pos,min(pos+257,len(data)))
        if end<0:raise ValueError('unterminated or overlong filename')
        name=take(end-pos+1)[:-1].decode('cp437')
        timestamp=struct.unpack('<I',take(4))[0]
        flags=take(1)[0]
        parameters=[0,1]
        for index,mask in enumerate((0x80,0x40)):
            if flags&mask:parameters[index]=struct.unpack('<h',take(2))[0]
        original,packed,crc=struct.unpack('<III',take(12))
        start=pos;length=take(1)[0]
        if length<2:raise ValueError('invalid attribute block length')
        take(length-1)
        attrs=data[start:pos]
        if attrs[1]==0 and length<3:raise ValueError('truncated DOS attributes')
        method=flags&0x3f
        if method>3:raise ValueError('unknown member method')
        members.append(Member(name,timestamp,method,tuple(parameters),original,packed,crc,attrs.hex(),pos))
        take(packed)
    return dict(version='0.58',solid=bool(solid),memory_mb=memory,members=members,
                terminator_offset=pos-1,trailing_bytes=len(data)-pos)

def decode_stored(data, member):
    """Decode method 0 only, including CRC verification. No disk writes."""
    if member.method != 0:
        raise NotImplementedError('compressed member model is not reconstructed yet')
    payload=data[member.payload_offset:member.payload_offset+member.packed_size]
    if len(payload)!=member.original_size or zlib.crc32(payload)!=member.crc32:
        raise ValueError('stored member length or CRC mismatch')
    return payload

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('archive',type=pathlib.Path);a=p.parse_args()
    result=parse_archive(a.archive.read_bytes());result['members']=[asdict(m) for m in result['members']]
    print(json.dumps(result,indent=2))
