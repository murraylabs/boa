#!/usr/bin/env python3
"""Generate additional original-BOA archives for native decoder validation."""
import json,os,pathlib,random,shutil,struct,subprocess,wave,io
from benchmark import ROOT
work=ROOT/'work/validation';work.mkdir(exist_ok=True)
for name in ['BOA.EXE','CWSDPMI.EXE']:shutil.copy2(ROOT/'vendor/boa058'/name,work/name)
r=random.Random(580912)
fixtures={}
fixtures['pressure']=(1,False,{'INPUT':bytes(32+r.randrange(32) for _ in range(180000))})
fixtures['solid']=(1,True,{'A':(ROOT/'corpus/calgary/book2').read_bytes()[:65536],'B':(ROOT/'corpus/calgary/book1').read_bytes()[:65536],'C':b'a'*33000})
fixtures['runs']=(1,False,{'INPUT':bytes(range(256))*400+b'X'*100000})
for n in [0,1,8,9,11424,11425,22848]:fixtures[f'n{n}']=(1,False,{'INPUT':(b'abba hello world!\n'*2000)[:n]})
buf=io.BytesIO()
with wave.open(buf,'wb') as f:
 f.setparams((2,2,8000,0,'NONE','not compressed'));f.writeframes(b''.join(struct.pack('<hh',(i%600)*50-15000,15000-(i%600)*50) for i in range(20000)))
fixtures['wav']=(1,False,{'INPUT.WAV':buf.getvalue()})
w,h=128,128;pixels=bytes(v for y in range(h) for x in range(w) for v in (x*2,y*2,(x+y)%256))
bmp=b'BM'+struct.pack('<IHHI',54+len(pixels),0,0,54)+struct.pack('<IiiHHIIiiII',40,w,h,1,24,0,len(pixels),0,0,0,0)+pixels
fixtures['bmp']=(1,False,{'INPUT.BMP':bmp})
fixtures['669']=(1,False,{'INPUT.669':bytes(range(256))*300})
commands=['@echo off'];manifest=[]
for label,(memory,solid,files) in fixtures.items():
 d=work/label
 if d.exists():shutil.rmtree(d)
 d.mkdir()
 for name,content in files.items():(d/name).write_bytes(content)
 commands += [f'cd {label}',f'..\\boa -m{memory} '+('-s ' if solid else '')+'A.B58 '+' '.join(files)+' > ENCODE.LOG','mkdir OUT','cd OUT','..\\..\\boa -e ..\\A.B58 > DECODE.LOG','cd ..','cd ..']
 manifest.append(dict(case=label,memory=memory,solid=solid,files=list(files)))
commands+=['exit'];(work/'RUN.BAT').write_bytes(('\r\n'.join(commands)+'\r\n').encode())
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
with (work/'emulator.log').open('wb') as log:
 subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','RUN.BAT'],env=env,stdout=log,stderr=log,timeout=600,check=True)
for row in manifest:
 for name in row['files']:
  d=work/row['case'];assert (d/name).read_bytes()==(d/'OUT'/name).read_bytes(),(row['case'],name)
 row['original_boa_roundtrip']=True
(ROOT/'results/validation-fixtures.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(f'{len(manifest)} original BOA archive round trips verified')
