#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check ROM guards and transparent commands using --emulation VICE build objects."""
import argparse,subprocess
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--object-dir',type=Path,default=root/'build/vice-emulation')
p.add_argument('rom',type=Path,nargs='+');a=p.parse_args()
objects=sorted(f for f in a.object_dir.glob('*.o') if f.name!='bridge.o')
assert objects, 'Run tools/build_browser_vice_test.py --emulation first'
exe=a.object_dir/'test-hooks'
subprocess.run(['g++','-std=c++11','-DRPI3=1','-DPI1551_NATIVE_TCBM_TEST','-Isrc','-Iuspi/include','tests/d64_hooks_native.cpp',*objects,'-Wl,--gc-sections','-o',exe],cwd=root,check=True)
subprocess.run([exe,*a.rom],cwd=root,check=True)
