#!/usr/bin/env python3
"""Round trips, deterministic output, repeated data and malformed experimental streams."""
import os, pathlib, random, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
BINARY = pathlib.Path(os.environ.get('BOA_BINARY', ROOT/'native/boa')).resolve()
MODES = ('on', 'off', 'all', 'mix', 'all,tables,refine')
with tempfile.TemporaryDirectory() as temporary:
    root = pathlib.Path(temporary)
    rng = random.Random(58)
    cases = [b'', b'A', bytes(range(256)), b'A'*100000,
             (b'The population was 12345 in 1998.\n'*4000), rng.randbytes(200000),
             (rng.randbytes(10000)+b' repeated phrase '*1000)*40,
             ''.join(f'{p:,} people on {a/10} km is {p*10/a:.1f} per km ({p*25.9/a:.1f} per mi); '
                     f'{100*k/p:.2f}% of them, 007 and 1,2,3.4.5 and 12345678901234567890123456789\n'
                     for p, a, k in ((rng.randrange(1, 30000), rng.randrange(1, 900), rng.randrange(0, 40))
                                     for _ in range(3000))).encode()]
    for i, data in enumerate(cases):
        source = root/f'in{i}'; source.write_bytes(data)
        for mode in MODES:
            archive=root/f'{i}-{mode}.bxm'; output=root/f'{i}-{mode}.out'
            def run(action, src, dst, success=True):
                p=subprocess.run([str(BINARY),'--experimental-copy',action,'32',str(src),str(dst),mode],capture_output=True)
                assert (p.returncode==0)==success, p.stderr.decode(errors='replace')
                assert b'runtime error:' not in p.stderr and b'AddressSanitizer' not in p.stderr, p.stderr
            run('encode',source,archive); run('decode',archive,output)
            assert output.read_bytes()==data
            second=root/'second'; run('encode',source,second)
            assert archive.read_bytes()==second.read_bytes(); second.unlink()
            broken=root/'broken'; broken.write_bytes(archive.read_bytes()[:-1])
            run('decode',broken,root/'bad-output',False)
            assert not (root/'bad-output').exists()
            corrupt=bytearray(archive.read_bytes()); corrupt[12]^=1; broken.write_bytes(corrupt)
            run('decode',broken,root/'bad-output',False)
            assert not (root/'bad-output').exists()
    print(f'{len(MODES)*len(cases)} experimental round trips (copy on, off, all experts, mixer alone and everything), deterministic encoding, repeated data, truncation and CRC rejection passed')
