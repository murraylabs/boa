#!/usr/bin/env python3
"""Compatibility build entry point; normal builds use make -C native."""
import pathlib, subprocess
ROOT=pathlib.Path(__file__).resolve().parents[1]
with (ROOT/'evidence/native-build.log').open('w') as out:
    result=subprocess.run(['make','-C',str(ROOT/'native')],stdout=out,stderr=out)
print('compiler status',result.returncode)
raise SystemExit(result.returncode)
