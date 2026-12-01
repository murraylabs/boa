#!/usr/bin/env python3
"""Check combined-command dispatch and original flag aliases."""
import pathlib,subprocess,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
BIN=ROOT/'native/boa'
def run(*args):
    return subprocess.run([str(BIN),*map(str,args)],capture_output=True,timeout=60)
with tempfile.TemporaryDirectory(prefix='boa-combined-') as temp:
    temp=pathlib.Path(temp);source=temp/'INPUT'
    source.write_bytes((ROOT/'corpus/calgary/bib').read_bytes())
    archives=[]
    for i,flags in enumerate([['encode','-m','15'],['-a','-m15','-p0'],['-m15']]):
        archive=temp/f'{i}.b58'
        result=run(*flags,archive,source)
        assert result.returncode==0,result.stderr
        archives.append(archive.read_bytes())
        for command in ['test','-t']:
            result=run(command,archive);assert result.returncode==0,result.stderr
        for command in ['decode','-x']:
            output=temp/f'out-{i}-{command}'
            result=run(command,archive,'--output',output)
            assert result.returncode==0,result.stderr
            assert (output/'INPUT').read_bytes()==source.read_bytes()
    legacy=temp/'legacy.b58'
    subprocess.run([str(ROOT/'native/boa-encoder'),'-m','15',str(legacy),str(source)],check=True,capture_output=True)
    assert all(a==legacy.read_bytes() for a in archives),'combined encoder changed archive bytes'
    assert run('--help').returncode==0
    for args in [[],['test'],['decode'],['-m8193',temp/'bad',source],['--unknown',temp/'bad',source],['-e']]:
        assert run(*args).returncode!=0,args
print('Combined CLI: encoding, extraction, test, original aliases, byte identity and invalid arguments passed')
