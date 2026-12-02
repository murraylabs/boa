#!/usr/bin/env python3
"""Quick screening of experimental model features on small enwik9 slices.

Every feature set is encoded on three samples (start of the file, the
bot-written census block, and later general text) and compared with the `off`
control at the same model budget. Results are cached by binary hash, so only
new feature sets cost time. Pass --verify to decode and compare as well.

    python3 scripts/experiment.py copy mask copy,mask
    python3 scripts/experiment.py --megabytes 32 all

Small samples understate anything that needs long history; confirm a promising
feature at a larger --megabytes before believing its size.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import pathlib
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]
WORK = ROOT / 'work' / 'experiment'
SAMPLES = {'start': 0, 'census': 500, 'late': 800}  # offsets into enwik9, in MB
DEFAULT_FEATURES = ['lean,step,vote', 'tables,refine', 'lean,step,vote,tables,refine']


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('features', nargs='*', default=DEFAULT_FEATURES,
                        help='feature sets, e.g. copy or copy,mask (default: best experts, mixer alone, both)')
    parser.add_argument('--megabytes', type=int, default=8, help='size of each sample')
    parser.add_argument('--memory', type=int, default=64, help='model budget in MiB')
    parser.add_argument('--corpus', default=os.environ.get('BOA_ENWIK9', str(ROOT / 'corpus' / 'enwik9')))
    parser.add_argument('--binary', default=str(ROOT / 'native' / 'boa'))
    parser.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) - 1))
    parser.add_argument('--verify', action='store_true', help='also decode and compare every result')
    return parser.parse_args()


def prepare_samples(corpus, megabytes):
    directory = WORK / 'samples'
    directory.mkdir(parents=True, exist_ok=True)
    paths = {}
    for name, offset in SAMPLES.items():
        path = directory / f'{name}-{megabytes}.bin'
        if not path.exists() or path.stat().st_size != megabytes * 1000000:
            with open(corpus, 'rb') as source:
                source.seek(offset * 1000000)
                data = source.read(megabytes * 1000000)
            if len(data) != megabytes * 1000000:
                raise SystemExit(f'{corpus} is too short for the {name} sample')
            path.write_bytes(data)
        paths[name] = path
    return paths


def encode(binary, memory, sample, features, verify):
    """Return (compressed bytes, seconds) for one sample and feature set."""
    with tempfile.TemporaryDirectory(dir=WORK) as temporary:
        root = pathlib.Path(temporary)
        started = time.monotonic()
        if features == 'plain':
            archive = root / 'plain.b58'
            subprocess.run([binary, '-a', f'-m{memory}', '--force-compress', str(archive), sample.name],
                           cwd=sample.parent, check=True, capture_output=True)
        else:
            archive = root / 'sample.bxm'
            subprocess.run([binary, '--experimental-copy', 'encode', str(memory), str(sample), str(archive), features],
                           check=True, capture_output=True)
        seconds = time.monotonic() - started
        if verify and features != 'plain':
            output = root / 'decoded'
            subprocess.run([binary, '--experimental-copy', 'decode', str(memory), str(archive), str(output), features],
                           check=True, capture_output=True)
            if output.read_bytes() != sample.read_bytes():
                raise SystemExit(f'round trip failed: {features} on {sample.name}')
        return archive.stat().st_size, round(seconds, 1)


def main():
    arguments = parse_arguments()
    # Plain BOA runs from the sample directory, so a relative binary path must be resolved first.
    arguments.binary = str(pathlib.Path(arguments.binary).resolve())
    WORK.mkdir(parents=True, exist_ok=True)
    samples = prepare_samples(arguments.corpus, arguments.megabytes)
    binary_hash = hashlib.sha256(pathlib.Path(arguments.binary).read_bytes()).hexdigest()[:16]
    cache_path = WORK / 'cache.json'
    cache = json.loads(cache_path.read_text()) if cache_path.exists() else {}

    rows = ['plain', 'off'] + [f for f in arguments.features if f not in ('plain', 'off')]

    def key(features, name):
        check = ':verified' if arguments.verify and features != 'plain' else ''
        # Plain BOA does not go through the experimental code, so it is not re-run per build.
        build = 'legacy' if features == 'plain' else binary_hash
        return f'{build}:{name}:{arguments.megabytes}:{arguments.memory}:{features}{check}'

    pending = [(f, n) for f in rows for n in samples if key(f, n) not in cache]
    with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
        futures = {pool.submit(encode, arguments.binary, arguments.memory, samples[n], f, arguments.verify): (f, n)
                   for f, n in pending}
        for future in concurrent.futures.as_completed(futures):
            features, name = futures[future]
            size, seconds = future.result()
            cache[key(features, name)] = {'bytes': size, 'seconds': seconds}
            cache_path.write_text(json.dumps(cache, indent=1, sort_keys=True) + '\n')

    names = list(samples)
    control = {n: cache[key('off', n)]['bytes'] for n in names}
    control_total = sum(control.values())
    width = max(len(f) for f in rows) + 2
    print(f'{arguments.megabytes} MB per sample, {arguments.memory} MiB budget; change is against "off"')
    print(f'{"features":<{width}}' + ''.join(f'{n:>10}' for n in names) + f'{"total bytes":>14}{"change":>9}{"s/sample":>10}')
    for features in rows:
        sizes = {n: cache[key(features, n)]['bytes'] for n in names}
        total = sum(sizes.values())
        seconds = max(cache[key(features, n)]['seconds'] for n in names)
        cells = ''.join(f'{100 * (sizes[n] - control[n]) / control[n]:>+9.2f}%' for n in names)
        print(f'{features:<{width}}{cells}{total:>14,}{100 * (total - control_total) / control_total:>+8.2f}%{seconds:>10.1f}')


if __name__ == '__main__':
    main()
