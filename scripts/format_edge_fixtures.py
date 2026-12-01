#!/usr/bin/env python3
"""Cross-check directory framing and both optional preprocessing parameters."""
import json,os,pathlib,shutil,struct,subprocess,sys,zlib
from benchmark import ROOT
sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
work=ROOT/'work/format-edges'
if work.exists():shutil.rmtree(work)
work.mkdir()
for name in ['BOA.EXE','CWSDPMI.EXE']:shutil.copy2(ROOT/'vendor/boa058'/name,work/name)
(work/'dirs/DIR/SUB').mkdir(parents=True)
(work/'dirs/DIR/A').write_bytes(b'first directory member\n'*500)
(work/'dirs/DIR/SUB/B').write_bytes(b'nested directory member\n'*400)
d=work/'params';d.mkdir()
original=bytes((i//7+i%13)%256 for i in range(4093))
lag,stride=3,5
filtered=bytearray(original)
for i in range(len(filtered)-1,lag-1,-1):filtered[i]=(filtered[i]-filtered[i-lag])&255
transformed=b''.join(bytes(filtered[i::stride]) for i in range(stride))
(d/'INPUT').write_bytes(transformed)
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
def run(lines):
 (work/'RUN.BAT').write_bytes(('\r\n'.join(['@echo off']+lines+['exit'])+'\r\n').encode())
 with (work/'emulator.log').open('ab') as log:
  subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','RUN.BAT'],env=env,stdout=log,stderr=log,check=True,timeout=120)
run(['cd dirs','..\\boa -m1 -r -ps A.B58 DIR\\*.* > ENCODE.LOG','mkdir OUT','cd OUT','..\\..\\boa -x ..\\A.B58 > DECODE.LOG','cd ..','cd ..','cd params','..\\boa -m1 A.B58 INPUT > ENCODE.LOG','cd ..'])
for source in (work/'dirs/DIR').rglob('*'):
 if source.is_file():assert source.read_bytes()==(work/'dirs/OUT'/source.relative_to(work/'dirs')).read_bytes()
# Add an explicit empty-directory member and verify it with BOA's decoder.
# The nested-file archive itself was produced unchanged by BOA above.
directory_archive=work/'dirs/A.B58'
b=directory_archive.read_bytes()
entry=b'EMPTY/\0'+struct.pack('<IBIII',946684800,3,0,0,0)+b'\x03\x00\x10'
directory_archive.write_bytes(b[:7]+entry+b[7:])
(work/'dirs/EMPTY').mkdir()
run(['cd dirs','mkdir OUT2','cd OUT2','..\\..\\boa -x ..\\A.B58 > DECODE.LOG','cd ..','cd ..'])
assert (work/'dirs/OUT2/EMPTY').is_dir()
# This archive is derived from an original-BOA compressed stream. Add the two
# parameter fields and the original CRC, then verify with BOA's own decoder.
data=(d/'A.B58').read_bytes();m=parse_archive(data)['members'][0];assert m.method==1
flags=7+len(m.name)+1+4
modified=data[:flags]+bytes([data[flags]|0xc0])+struct.pack('<hh',lag,stride)+data[flags+1:]
crc_offset=flags+1+4+8
modified=modified[:crc_offset]+struct.pack('<I',zlib.crc32(original))+modified[crc_offset+4:]
(d/'A.B58').write_bytes(modified);(d/'INPUT').write_bytes(original)
run(['cd params','mkdir OUT','cd OUT','..\\..\\boa -e ..\\A.B58 > DECODE.LOG','cd ..','cd ..'])
assert (d/'OUT/INPUT').read_bytes()==original
(ROOT/'results/format-edge-fixtures.json').write_text(json.dumps(dict(directories_original_roundtrip=True,explicit_directory_member='derived archive verified by original BOA',parameter_fixture='derived archive verified by original BOA',parameters=[lag,stride],roundtrip=True),indent=2)+'\n')
print('Directory and optional-parameter fixtures verified with original BOA')
