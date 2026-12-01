#!/usr/bin/env python3
"""Differential test: reconstructed Python vs original x86 arithmetic routines."""
import json,pathlib,random,struct,sys
from unicorn import Uc,UC_ARCH_X86,UC_MODE_32,UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EAX,UC_X86_REG_EIP,UC_X86_REG_ESP
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'src'))
from boa_range import RangeDecoder

class Oracle:
    def __init__(self,data):
        self.data=data;self.position=0;self.calls=0
        self.uc=Uc(UC_ARCH_X86,UC_MODE_32);self.uc.mem_map(0,0x200000)
        binary=(ROOT/'vendor/boa058/BOA.EXE').read_bytes()
        layout=json.loads((ROOT/'evidence/boa-layout.json').read_text())
        for section in layout['sections']:
            if section['raw_offset']:
                offset=layout['coff_offset']+section['raw_offset']
                self.uc.mem_write(section['virtual_address'],binary[offset:offset+section['size']])
        self.uc.hook_add(UC_HOOK_CODE,self.read_byte,begin=0xc7fc,end=0xc7fc)
        self.call(0xa258,1)
    def read_byte(self,uc,address,size,user_data):
        value=self.data[self.position] if self.position<len(self.data) else 0xffffffff
        if self.position<len(self.data):self.position+=1
        stack=uc.reg_read(UC_X86_REG_ESP)
        ret=struct.unpack('<I',uc.mem_read(stack,4))[0]
        uc.reg_write(UC_X86_REG_EAX,value);uc.reg_write(UC_X86_REG_ESP,stack+4);uc.reg_write(UC_X86_REG_EIP,ret)
    def call(self,address,*args):
        stack=0x1f0000
        self.uc.mem_write(stack,struct.pack('<'+'I'*(len(args)+1),0x1ff000,*args))
        self.uc.reg_write(UC_X86_REG_ESP,stack)
        self.uc.emu_start(address,0x1ff000,count=100000)
        assert self.uc.reg_read(UC_X86_REG_EIP)==0x1ff000,'instruction budget exceeded'
        return self.uc.reg_read(UC_X86_REG_EAX)
    def state(self):
        def word(addr):return struct.unpack('<I',self.uc.mem_read(addr,4))[0]
        return (word(0x1a634),word(0x1a638),word(0x1a624),word(0x1a628),self.position)

r=random.Random(58091);checks=0
# Include EOF behavior and real BOA payloads, in addition to random streams.
streams=[b'',b'\x00',b'\xff'*3]+[bytes(r.randrange(256) for _ in range(8192)) for _ in range(12)]
from boa_format import parse_archive
for case in ['calgary_bib','calgary_book2','reduce001']:
    data=(ROOT/'work'/case/'A.B58').read_bytes();m=parse_archive(data)['members'][0]
    streams.append(data[m.payload_offset:m.payload_offset+m.packed_size])
for data in streams:
    py=RangeDecoder(data);native=Oracle(data)
    assert native.state()==(py.code,py.range,py.bit_index,py.current_byte,py.position)
    for _ in range(1000):
        total=r.randint(1,0x4000);target=py.target(total)
        assert target==native.call(0xa2e8,total)
        assert 0<=target<total
        low=r.randint(0,target);high=r.randint(target+1,total)
        py.update(low,high,total);native.call(0xa338,low,high,total)
        assert native.state()==(py.code,py.range,py.bit_index,py.current_byte,py.position)
        checks+=1
result=dict(streams=len(streams),interval_updates=checks,state_and_target_equal=True,seed=58091)
(ROOT/'results/range-oracle.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result))
