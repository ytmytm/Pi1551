#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise ROM-compatible DOS text handling against FAT and VICE-created images."""
import argparse,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--c1541',type=Path,required=True);a=p.parse_args()
objects=sorted(f for f in (root/'build/vice-emulation').glob('*.o') if f.name!='bridge.o')
assert objects,'Build the native emulation adapter first'
exe=root/'build/vice-emulation/test-browser-text'
subprocess.run(['g++','-std=c++11','-DRPI3=1','-DPI1551_NATIVE_TCBM_TEST','-Isrc','-Iuspi/include','tests/browser_text_native.cpp',*objects,'-Wl,--gc-sections','-o',exe],cwd=root,check=True)
with tempfile.TemporaryDirectory(prefix='pi1551-text-') as temporary:
    card=Path(temporary);(card/'fat').mkdir()
    (card/'fat/check').write_bytes(b'\x00\x50'+bytes(range(129)))
    (card/'fat/other').write_bytes(b'other')
    for kind in ('d64','d71','d80','d81','d82'):
        subprocess.run([a.c1541,'-format','text,01',kind,card/('disk.'+kind),'-write',card/'fat/check','check','-write',card/'fat/other','other'],check=True,stdout=subprocess.DEVNULL)
    subprocess.run([exe,card],cwd=root,check=True)
