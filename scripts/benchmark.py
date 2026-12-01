#!/usr/bin/env python3
"""Run historical binaries in DOSBox; require byte-exact decoding for every result."""
import argparse, hashlib, json, os, pathlib, shutil, subprocess, time
ROOT = pathlib.Path(__file__).resolve().parents[1]
CALGARY = 'bib book1 book2 geo news obj1 obj2 paper1 paper2 pic progc progl progp trans'.split()
def sha(data): return hashlib.sha256(data).hexdigest()
def run_case(source, label, timeout):
    work = ROOT / 'work' / label
    if work.exists(): shutil.rmtree(work)
    work.mkdir(parents=True)
    data = source.read_bytes()
    (work / 'INPUT').write_bytes(data)
    os.utime(work / 'INPUT', (946684800, 946684800))
    for name in ['BOA.EXE', 'CWSDPMI.EXE']:
        shutil.copy2(ROOT / 'vendor/boa058' / name, work / name)
    shutil.copy2(ROOT / 'vendor/ppmz_4gw/ppmz4gw.exe', work / 'PPMZ.EXE')
    shutil.copy2(ROOT / 'downloads/dos4gw.exe', work / 'DOS4GW.EXE')
    commands = ['@echo off', 'boa -m15 a.b58 input > boa.log',
                'ppmz input a.ppz > ppmz.log', 'mkdir out', 'cd out',
                '..\\boa -e ..\\a.b58 > extract.log', 'cd ..',
                'ppmz a.ppz decoded > decode.log', 'echo done > done.txt', 'exit']
    (work / 'RUN.BAT').write_bytes(('\r\n'.join(commands)+'\r\n').encode())
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
    env['LD_LIBRARY_PATH'] = str(ROOT / 'vendor/runtime/usr/lib/x86_64-linux-gnu')
    cmd = [str(ROOT / 'vendor/runtime/usr/bin/dosbox'), '-conf', str(ROOT/'dosbox.conf'),
           '-c', f'mount c "{work}"', '-c', 'c:', '-c', 'run.bat']
    config_bytes=(ROOT/'dosbox.conf').read_bytes()
    (work/'dosbox.conf').write_bytes(config_bytes)
    cmd[2]=str(work/'dosbox.conf')
    start = time.monotonic()
    with (work/'emulator.log').open('wb') as log:
        subprocess.run(cmd, env=env, stdout=log, stderr=log, timeout=timeout, check=True)
    if not (work/'DONE.TXT').exists(): raise RuntimeError(f'{label}: batch incomplete')
    row = dict(case=label, input_bytes=len(data), input_sha256=sha(data),
               emulator_seconds=round(time.monotonic()-start, 3),
               boa_options='-m15', ppmz_options='default',
               emulator_config_sha256=sha(config_bytes))
    for codec, archive, decoded in [('boa','A.B58','OUT/INPUT'), ('ppmz','A.PPZ','DECODED')]:
        output=(work/decoded).read_bytes()
        if output != data: raise RuntimeError(f'{label}: {codec} round trip mismatch')
        packed=(work/archive).read_bytes()
        row[codec]=dict(archive_bytes=len(packed), bpb=8*len(packed)/max(1,len(data)),
                        archive_sha256=sha(packed), roundtrip=True)
    row['boa_advantage_bytes']=row['ppmz']['archive_bytes']-row['boa']['archive_bytes']
    return row

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--suite', choices=['calgary','probes'], default='calgary')
    parser.add_argument('--timeout', type=int, default=600)
    parser.add_argument('--files', nargs='*', choices=CALGARY)
    args=parser.parse_args()
    if args.suite=='calgary':
        cases=[(ROOT/'corpus/calgary'/n, n) for n in (args.files or CALGARY)]
    else: cases=[(p, p.stem) for p in sorted((ROOT/'probes').glob('*.bin'))]
    report=ROOT/'results'/f'{args.suite}.jsonl'
    with report.open('w') as out:
        for path,label in cases:
            try:
                row=run_case(path, args.suite+'_'+label, args.timeout)
            except (subprocess.TimeoutExpired, subprocess.CalledProcessError, OSError, RuntimeError) as exc:
                row=dict(case=args.suite+'_'+label, error=str(exc), roundtrip=False)
            out.write(json.dumps(row)+'\n');out.flush()
            print(json.dumps(row), flush=True)
if __name__=='__main__': main()
