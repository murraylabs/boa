#!/usr/bin/env python3
"""Controlled BOA archive framing experiments, each independently decoded."""
import json,os,pathlib,shutil,subprocess
from benchmark import ROOT,sha
work=ROOT/'work/headers'
if work.exists():shutil.rmtree(work)
work.mkdir()
for n in ['BOA.EXE','CWSDPMI.EXE']:shutil.copy2(ROOT/'vendor/boa058'/n,work/n)
data=b'This is a controlled BOA archive header experiment.\n'*5
cases=[]
for memory in [1,2,4,7,15]:cases.append((f'm{memory}',str(memory),'INPUT',False,data,946684800))
cases += [('short','15','A',False,data,946684800),('long','15','LONGNAME.TXT',False,data,946684800),
          ('solid','15','INPUT',True,data,946684800),('empty','15','EMPTY',False,b'',946684800),
          ('time','15','TIMED',False,data,946771200)]
commands=['@echo off']
for label,memory,name,solid,content,stamp in cases:
 d=work/label;d.mkdir();(d/name).write_bytes(content);os.utime(d/name,(stamp,stamp))
 commands += [f'cd {label}',f'..\\boa -m{memory} '+('-s ' if solid else '')+f'a.b58 {name} > encode.log',
              'mkdir out','cd out','..\\..\\boa -e ..\\a.b58 > decode.log','cd ..','cd ..']
for label,solid in [('multi',False),('msolid',True)]:
 d=work/label;d.mkdir()
 for name in ['A','B']:
  (d/name).write_bytes(data);os.utime(d/name,(946684800,946684800))
 commands += [f'cd {label}','..\\boa -m15 '+('-s ' if solid else '')+'a.b58 A B > encode.log',
              'mkdir out','cd out','..\\..\\boa -e ..\\a.b58 > decode.log','cd ..','cd ..']
commands += ['exit']
(work/'RUN.BAT').write_bytes(('\r\n'.join(commands)+'\r\n').encode())
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
with (work/'emulator.log').open('wb') as out:
 subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','run.bat'],env=env,stdout=out,stderr=out,check=True,timeout=60)
rows=[]
for label,memory,name,solid,content,stamp in cases:
 d=work/label
 try:
  a=(d/'A.B58').read_bytes();decoded=(d/'OUT'/name).read_bytes();assert decoded==content
  rows.append(dict(case=label,memory=int(memory),filename=name,solid=solid,timestamp=stamp,input_bytes=len(content),archive_bytes=len(a),hex=a.hex(),roundtrip=True,input_sha256=sha(content)))
 except (OSError,AssertionError) as exc:rows.append(dict(case=label,error=str(exc),roundtrip=False))
for label in ['multi','msolid']:
 d=work/label
 for name in ['A','B']:assert (d/'OUT'/name).read_bytes()==data
 rows.append(dict(case=label,files=['A','B'],roundtrip=True,archive_bytes=(d/'A.B58').stat().st_size))
(ROOT/'evidence/header-probes.json').write_text(json.dumps(rows,indent=2)+'\n')
print(json.dumps(rows,indent=2))
