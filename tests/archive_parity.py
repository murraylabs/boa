#!/usr/bin/env python3
"""Bidirectional BOA command/format compatibility and transactional regressions."""
import hashlib,json,os,pathlib,random,shutil,subprocess,sys,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'src'))
from boa_format import parse_archive
BIN=ROOT/'native/boa'
work=pathlib.Path(tempfile.mkdtemp(prefix='parity-',dir=ROOT/'work'))
for name in ['BOA.EXE','CWSDPMI.EXE']:shutil.copy2(ROOT/'vendor/boa058'/name,work/name)
env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy',LD_LIBRARY_PATH=str(ROOT/'vendor/runtime/usr/lib/x86_64-linux-gnu'))
checks=[]
def native(cwd,*args,ok=True):
    p=subprocess.run([str(BIN),*map(str,args)],cwd=cwd,capture_output=True,timeout=120)
    if ok:assert p.returncode==0,(cwd,args,p.stderr)
    else:assert p.returncode!=0,(cwd,args,'unexpected success')
    return p

def dos(lines,label):
    (work/'RUN.BAT').write_bytes(('\r\n'.join(['@echo off']+lines+['exit'])+'\r\n').encode())
    with (work/f'{label}.LOG').open('wb') as log:
        subprocess.run([str(ROOT/'vendor/runtime/usr/bin/dosbox'),'-conf',str(ROOT/'dosbox.conf'),'-c',f'mount c "{work}"','-c','c:','-c','RUN.BAT'],env=env,stdout=log,stderr=log,check=True,timeout=300)

def archive(path):return parse_archive(path.read_bytes())
def names(path):return {m.name for m in archive(path)['members']}
def records(path):
    data=path.read_bytes();start=7;result={}
    for m in parse_archive(data)['members']:
        end=m.payload_offset+m.packed_size;result[m.name]=data[start:end];start=end
    return result

def verify(directory,container,output):
    for m in archive(container)['members']:
        if m.method==3:assert (output/m.name).is_dir();continue
        assert (output/m.name).read_bytes()==(directory/m.name).read_bytes(),(container,m.name)

rng=random.Random(580059)
cases=[('default',[],['DIR/*.*']),('recursive',['-r'],['DIR/*.*']),
       ('path0',['-r','-p0'],['DIR/*.*']),('pathr',['-r','-pr'],['DIR/*.*']),
       ('paths',['-r','-ps'],['DIR/*.*']),
       ('exclude',['-r','-ps','-XDIR/SUB/B.TXT'],['DIR/*.*']),
       ('system_flag',['-r','-ps','-S'],['DIR/*.*'])]
for memory in [1,2,7,15]:
    cases.append((f'solid{memory}',['-r','-ps','-s',f'-m{memory}'],['DIR/*.*']))
lines=[];rows=[]
for i,(label,flags,specs) in enumerate(cases):
    directory=work/f'C{i:03d}';(directory/'DIR/SUB').mkdir(parents=True)
    payloads={'DIR/A.TXT':b'alpha probability model\n'*900,
              'DIR/SUB/B.TXT':b'alpha probability model\n'*1100,
              'DIR/SUB/C.BIN':rng.randbytes(20000),
              'DIR/SUB/EMPTY':b'',
              'DIR/SUB/LONG':(bytes(range(256))*20+b'run'*300)*5}
    if label.startswith('solid'):
        payloads['DIR/SUB/PRESS']=bytes(rng.randrange(32)+65 for _ in range(90000))
    for name,data in payloads.items():(directory/name).write_bytes(data)
    native(directory,*flags,'N.B58',*specs)
    native(directory,'-t','N.B58')
    native(directory,'-x','N.B58','--output','NX')
    # Map stored path variants back to their source basename (unique here).
    for m in archive(directory/'N.B58')['members']:
        source=next(data for name,data in payloads.items() if pathlib.PurePosixPath(name).name==pathlib.PurePosixPath(m.name).name)
        assert (directory/'NX'/m.name).read_bytes()==source
    (directory/'OX').mkdir()
    dosflags=[x.replace('/','\\') for x in flags]
    dosspecs=[x.replace('/','\\') for x in specs]
    lines += [f'cd C{i:03d}',f'..\\BOA {" ".join(dosflags)} O.B58 {" ".join(dosspecs)} > ENCODE.LOG','cd OX','..\\..\\BOA -x ..\\N.B58 > DECODE.LOG','cd ..','cd ..']
    rows.append(dict(case=label,directory=directory.name,native_members=sorted(names(directory/'N.B58'))))
print('Native path/solid cases passed; running original BOA',flush=True)
dos(lines,'ROUNDTRIP')
for row in rows:
    directory=work/row['directory'];original=directory/'O.B58';ours=directory/'N.B58'
    assert names(original)==names(ours),(row['case'],names(original),names(ours))
    native(directory,'-x','O.B58','--output','ONX')
    for name in names(ours):
        assert (directory/'NX'/name).read_bytes()==(directory/'OX'/name).read_bytes(),(row['case'],name,'original decoder')
        assert (directory/'NX'/name).read_bytes()==(directory/'ONX'/name).read_bytes(),(row['case'],name,'native decoder')
    listing=native(directory,'-v','O.B58').stdout.decode()
    assert all(name in listing for name in names(original))
    row.update(original_decodes_native=True,native_decodes_original=True,path_names_equal=True)
    print(row['case'],'bidirectional exact',flush=True)

# -r also searches subdirectories for an explicitly named existing file.
exact=work/'EXACT';(exact/'DIR/SUB').mkdir(parents=True)
(exact/'DIR/A.TXT').write_bytes(b'root exact filename'*200)
(exact/'DIR/SUB/A.TXT').write_bytes(b'nested exact filename'*200)
native(exact,'-r','-pr','N.B58','DIR/A.TXT')
(exact/'OX').mkdir()
dos(['cd EXACT','..\\BOA -r -pr O.B58 DIR\\A.TXT > ENCODE.LOG',
     'cd OX','..\\..\\BOA -x ..\\N.B58 > DECODE.LOG','cd ..','cd ..'],'EXACT')
native(exact,'-x','O.B58','--output','ONX')
assert names(exact/'N.B58')==names(exact/'O.B58')=={'A.TXT','SUB/A.TXT'}
for name in names(exact/'N.B58'):
    assert (exact/'OX'/name).read_bytes()==(exact/'ONX'/name).read_bytes()==(exact/'DIR'/name).read_bytes()
checks.append('recursive_exact_filename_bidirectional')

# Original and native flat/selected extraction from the same nested archive.
case=work/'C004'
native(case,'-e','O.B58','--output','FLAT')
native(case,'-x','O.B58','DIR/SUB/B.TXT','--output','ONE')
(case/'OFLAT').mkdir();(case/'OONE').mkdir()
dos(['cd C004','cd OFLAT','..\\..\\BOA -e ..\\N.B58 > DECODE.LOG','cd ..','cd OONE','..\\..\\BOA -x ..\\N.B58 DIR\\SUB\\B.TXT > DECODE.LOG','cd ..','cd ..'],'SELECT')
for name in names(case/'N.B58'):
    base=pathlib.PurePosixPath(name).name
    assert (case/'FLAT'/base).read_bytes()==(case/'OFLAT'/base).read_bytes()
assert (case/'ONE/DIR/SUB/B.TXT').read_bytes()==(case/'OONE/DIR/SUB/B.TXT').read_bytes()
assert len(list((case/'ONE').rglob('*.*')))==1
checks.append('flat_and_selected_extraction_compared_with_original')

# Cross-edit archives; compare unchanged raw member records, not just output.
shutil.copy2(case/'O.B58',case/'EDIT.B58');before=records(case/'EDIT.B58')
(case/'NEW.TXT').write_bytes(b'newly appended\n'*400)
native(case,'-a','EDIT.B58','NEW.TXT')
after=records(case/'EDIT.B58');assert all(after[n]==b for n,b in before.items())
(case/'DIR/A.TXT').write_bytes(b'replacement content\n'*700)
native(case,'-a','-ps','EDIT.B58','DIR/A.TXT')
after=records(case/'EDIT.B58');assert all(after[n]==b for n,b in before.items() if n!='DIR/A.TXT')
native(case,'-d','EDIT.B58','DIR/SUB/B.TXT')
after=records(case/'EDIT.B58');assert 'DIR/SUB/B.TXT' not in after
assert all(after[n]==b for n,b in before.items() if n not in ['DIR/A.TXT','DIR/SUB/B.TXT'])
native(case,'-x','EDIT.B58','--output','EDITNX');verify(case,case/'EDIT.B58',case/'EDITNX')
(case/'EDITOX').mkdir()
shutil.copy2(case/'N.B58',case/'OEDIT.B58')
(case/'OEDITOUT').mkdir()
dos(['cd C004','cd EDITOX','..\\..\\BOA -x ..\\EDIT.B58 > DECODE.LOG','cd ..',
     '..\\BOA -a -ps OEDIT.B58 DIR\\A.TXT NEW.TXT > UPDATE.LOG',
     '..\\BOA -d OEDIT.B58 DIR\\SUB\\B.TXT > DELETE.LOG',
     'cd OEDITOUT','..\\..\\BOA -x ..\\OEDIT.B58 > DECODE.LOG','cd ..','cd ..'],'EDITS')
verify(case,case/'EDIT.B58',case/'EDITOX')
native(case,'-x','OEDIT.B58','--output','OEDITNX');verify(case,case/'OEDIT.B58',case/'OEDITNX')
assert names(case/'EDIT.B58')==names(case/'OEDIT.B58')
checks.append('bidirectional_append_replace_delete_and_unchanged_record_preservation')

# Select only a late solid member: preceding members must still update state.
solid=work/'C007';native(solid,'-x','O.B58','DIR/SUB/PRESS','--output','SELECTED')
assert (solid/'SELECTED/DIR/SUB/PRESS').read_bytes()==(solid/'DIR/SUB/PRESS').read_bytes()
checks.append('selected_solid_member')

# Hidden/system mapping on POSIX, failures, traversal, and default directory.
with tempfile.TemporaryDirectory(prefix='boa-parity-errors-') as temporary:
    d=pathlib.Path(temporary);(d/'A').write_bytes(b'alpha'*200);(d/'.HIDDEN').write_bytes(b'hidden');(d/'SYS').write_bytes(b'system')
    os.setxattr(d/'SYS','user.DOSATTRIB',b'0x24')
    native(d,'PLAIN','*');assert names(d/'PLAIN.b58')=={'A'}
    native(d,'-S','ALL.B58','A','.HIDDEN','SYS');assert names(d/'ALL.B58')=={'A','.HIDDEN','SYS'}
    native(d,'-e','ALL.B58','--output','ATTR');assert os.getxattr(d/'ATTR/SYS','user.DOSATTRIB')==b'0x24'
    (d/'CWD').mkdir();native(d/'CWD','-x','../PLAIN.b58');assert (d/'CWD/A').read_bytes()==(d/'A').read_bytes()
    original=(d/'PLAIN.b58').read_bytes()
    native(d,'-a','-m1','PLAIN.b58','A',ok=False);assert (d/'PLAIN.b58').read_bytes()==original
    native(d,'-d','PLAIN.b58','MISSING',ok=False);assert (d/'PLAIN.b58').read_bytes()==original
    native(d,'-a','PLAIN.b58','MISSING',ok=False);assert (d/'PLAIN.b58').read_bytes()==original
    (d/'COLLIDE').mkdir();(d/'COLLIDE/A').write_bytes(b'keep')
    native(d,'-x','PLAIN.b58','--output','COLLIDE',ok=False);assert (d/'COLLIDE/A').read_bytes()==b'keep'
    (d/'LINK').symlink_to(d/'CWD',target_is_directory=True)
    native(d,'-x','PLAIN.b58','--output','LINK',ok=False)
    # CRC corruption must not publish files or replace an edited archive.
    bad=bytearray(original);member=archive(d/'PLAIN.b58')['members'][0];bad[member.payload_offset-7]^=1
    (d/'BAD.B58').write_bytes(bad)
    native(d,'-x','BAD.B58','--output','BADOUT',ok=False);assert not (d/'BADOUT').exists()
    native(d,'-a','BAD.B58','A',ok=False);assert (d/'BAD.B58').read_bytes()==bad
    # Reject flatten collisions, symlink traversal and file/directory conflicts.
    (d/'TREE/X').mkdir(parents=True);(d/'TREE/Y').mkdir()
    (d/'TREE/X/SAME').write_bytes(b'one');(d/'TREE/Y/SAME').write_bytes(b'two')
    native(d,'-r','-ps','TREE.B58','TREE/*')
    native(d,'-e','TREE.B58','--output','DUP',ok=False);assert not (d/'DUP').exists()
    (d/'SYMDIR').symlink_to(d/'TREE',target_is_directory=True)
    native(d,'-r','SYMLINK.B58','SYMDIR/*',ok=False);assert not (d/'SYMLINK.B58').exists()
    (d/'CONFLICT').mkdir();(d/'CONFLICT/TREE').symlink_to(d/'CWD',target_is_directory=True)
    native(d,'-x','TREE.B58','--output','CONFLICT',ok=False)
    assert not (d/'CWD/X').exists()
    (d/'INPUTS').mkdir();(d/'INPUTS/TREE').write_bytes(b'file instead of directory')
    saved=(d/'TREE.B58').read_bytes()
    native(d,'-p0','TREE.B58','INPUTS/TREE',ok=False);assert (d/'TREE.B58').read_bytes()==saved
    # Review regressions: reject empty output before scanning uninitialized path bytes.
    failure=native(d,'-x','PLAIN.b58','--output','',ok=False)
    assert b'--output' in failure.stderr and failure.returncode==1
    assert (d/'PLAIN.b58').read_bytes()==original

    # Alternate slash spellings must replace a record, not create a duplicate.
    (d/'NORMAL').mkdir();(d/'NORMAL/A.TXT').write_bytes(b'first version')
    native(d,'-ps','NORMAL.B58','NORMAL/A.TXT')
    for spelling in ['NORMAL/', 'NORMAL///', 'NORMAL//A.TXT', 'NORMAL\\A.TXT']:
        content=('updated through '+spelling).encode()
        (d/'NORMAL/A.TXT').write_bytes(content)
        native(d,'-a','-ps','NORMAL.B58',spelling)
        members=archive(d/'NORMAL.B58')['members']
        assert len(members)==1 and members[0].name=='NORMAL/A.TXT'
        native(d,'-t','NORMAL.B58')
    native(d,'-x','NORMAL.B58','--output','NORMALOUT')
    assert (d/'NORMALOUT/NORMAL/A.TXT').read_bytes()==content

    # Explicit files must not bypass parent symlink checks without -r.
    native(d,'EXPLICIT.B58','SYMDIR/X/SAME',ok=False)
    assert not (d/'EXPLICIT.B58').exists()
    native(d,'-a','PLAIN.b58','SYMDIR/X/SAME',ok=False)
    assert (d/'PLAIN.b58').read_bytes()==original

    # Reject parent/child conflicts among new inputs, including case folding.
    (d/'FIRST').mkdir();(d/'FIRST/foo').write_bytes(b'parent file')
    (d/'SECOND/FOO').mkdir(parents=True);(d/'SECOND/FOO/bar').write_bytes(b'child file')
    for inputs in [('FIRST','SECOND'),('SECOND','FIRST')]:
        native(d,'-a','-r','-pr','INTRA.B58',*inputs,ok=False)
        assert not (d/'INTRA.B58').exists()
        native(d,'-a','-r','-pr','PLAIN.b58',*inputs,ok=False)
        assert (d/'PLAIN.b58').read_bytes()==original
    native(d,'-d','PLAIN.b58','*');assert not names(d/'PLAIN.b58');native(d,'-t','PLAIN.b58')
    assert not list(d.glob('.boa-write-*')) and not list(d.rglob('.boa-stage-*'))
    native(solid,'-a','N.B58','DIR/A.TXT',ok=False)
    native(solid,'-d','N.B58','*',ok=False)
checks += ['posix_hidden_system_attributes','default_extension_and_cwd_extraction','transactional_failure_checks','delete_all','solid_edit_refused','empty_output_rejected','normalized_update_paths','explicit_file_parent_symlink_rejected','intra_input_path_conflicts']
report=dict(work_directory=str(work),original_executable_sha256=hashlib.sha256((work/'BOA.EXE').read_bytes()).hexdigest(),bidirectional_cases=rows,additional_checks=checks)
(ROOT/'results/archive-parity.json').write_text(json.dumps(report,indent=2)+'\n')
print('All archive parity checks passed:',work,flush=True)
