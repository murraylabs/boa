#!/usr/bin/env python3
"""Restore extracted inputs after fetch.py; requires dpkg-deb on Linux."""
import pathlib,subprocess,zipfile
root=pathlib.Path(__file__).resolve().parents[1]
subprocess.run(['python3',str(root/'scripts/fetch.py')],check=True)
for archive,dest in [('boa058.zip','vendor/boa058'),('ppmz.zip','vendor/ppmz'),
                     ('ppmz_4gw.zip','vendor/ppmz_4gw'),('calgary.zip','corpus/calgary')]:
    target=root/dest;target.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(root/'downloads'/archive) as z:
        for info in z.infolist():
            # These distributions have flat paths. Reject unexpected nesting.
            if '/' in info.filename or '\\' in info.filename or info.filename in ('.','..'):
                raise ValueError(info.filename)
            name=info.filename.lower() if archive=='calgary.zip' else info.filename
            (target/name).write_bytes(z.read(info))
for package in sorted((root/'downloads').glob('*.deb')):
    subprocess.run(['dpkg-deb','-x',str(package),str(root/'vendor/runtime')],check=True)
for folder in ('results','work','probes','evidence'): (root/folder).mkdir(exist_ok=True)
