#!/usr/bin/env python3
"""Read DJGPP executable layout without executing or modifying the vendor binary."""
import hashlib,json,pathlib,struct,subprocess
root=pathlib.Path(__file__).resolve().parents[1]
data=(root/'vendor/boa058/BOA.EXE').read_bytes()
# DOS MZ stub size in pages; appended i386 COFF starts immediately after stub.
last,pages=struct.unpack_from('<HH',data,2)
offset=(pages-1)*512+(last or 512)
machine,nsections,timestamp,symptr,nsyms,optsize,flags=struct.unpack_from('<HHIIIHH',data,offset)
assert machine==0x14c, hex(machine)
sections=[]
for i in range(nsections):
    values=struct.unpack_from('<8sIIIIIIHHI',data,offset+20+optsize+40*i)
    name,paddr,vaddr,size,raw,rel,lines,nrel,nlines,sflags=values
    sections.append(dict(name=name.rstrip(b'\0').decode(), virtual_address=vaddr,
                         size=size,raw_offset=raw,flags=sflags))
report=dict(sha256=hashlib.sha256(data).hexdigest(),coff_offset=offset,
            machine=hex(machine),symbol_count=nsyms,symbol_table_offset=symptr,sections=sections)
(root/'evidence/boa-layout.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))

text_section=sections[0]
start=offset+text_section["raw_offset"]
raw=root/"evidence/boa-text.bin"
raw.write_bytes(data[start:start+text_section["size"]])
with (root/"evidence/boa-disassembly.txt").open("w") as out:
    subprocess.run(["objdump","-D","-b","binary","-m","i386",
                    "--adjust-vma="+str(text_section["virtual_address"]),str(raw)],
                   stdout=out,check=True)
