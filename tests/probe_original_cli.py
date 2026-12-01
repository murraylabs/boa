"""Record original BOA path, edit, selection and solid behavior."""
import pathlib, tempfile, shutil, subprocess, os, sys, json
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
work=pathlib.Path(tempfile.mkdtemp(prefix='cli-oracle-',dir=ROOT/'work'))
for name in ['BOA.EXE','CWSDPMI.EXE']:shutil.copy2(ROOT/'vendor/boa058'/name,work/name)
(work/'DIR/SUB').mkdir(parents=True);(work/'DIR/EMPTY').mkdir()
for name in ['ROOT.TXT','DIR/A.TXT','DIR/SUB/B.TXT','DIR/SUB/C.BIN']:(work/name).write_bytes((name+' testing compression\n').encode()*100)
commands=['@echo off']
for name,opts,files in [('DEFAULT','','DIR\\*.*'),('RECUR','-r','DIR\\*.*'),('PATH0','-r -p0','DIR\\*.*'),('PATHR','-r -pr','DIR\\*.*'),('PATHS','-r -ps','DIR\\*.*'),('DIRARG','-r -ps','DIR'),('EXCL','-r -ps -XB.TXT','DIR\\*.*'),('SOLID','-s','ROOT.TXT DIR\\A.TXT')]:
 commands += [f'boa -m1 {opts} {name}.B58 {files} > {name}.LOG']
commands += ['copy DEFAULT.B58 EDIT.B58','boa -a EDIT.B58 ROOT.TXT > APPEND.LOG','boa -a EDIT.B58 ROOT.TXT > REPLACE.LOG','boa -d EDIT.B58 A.TXT > DELETE.LOG','mkdir FLAT','cd FLAT','..\\boa -e ..\\PATHS.B58 > EXTRACT.LOG','cd ..','mkdir SELECT','cd SELECT','..\\boa -x ..\\PATHS.B58 B.TXT > EXTRACT.LOG','cd ..','exit']
(work/'RUN.BAT').write_bytes(('\r\n'.join(commands)+'\r\n').encode())
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
with (work/'DOSBOX.LOG').open('wb') as log:subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','RUN.BAT'],env=env,stdout=log,stderr=log,timeout=120,check=True)
result={}
for path in sorted(work.glob('*.B58')):
 a=parse_archive(path.read_bytes());result[path.stem]={'solid':a['solid'],'memory':a['memory_mb'],'members':[(m.name,m.method) for m in a['members']]}
print(work);print(json.dumps(result,indent=2));(ROOT/'results/original-cli-probes.json').write_text(json.dumps(dict(work=str(work),archives=result),indent=2))
