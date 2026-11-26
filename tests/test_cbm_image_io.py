#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Production FatFs adapter + image transactions, including injected failures."""
import argparse,subprocess,tempfile,os
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--c1541',required=True);a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='pi1551-images-') as folder:
 folder=Path(folder);exe=folder/'image-io'
 subprocess.run(['g++','-std=c++11','-g','-O1','-fsanitize=address,undefined','-fno-omit-frame-pointer','-Isrc','-Iuspi/include','tests/cbm_image_io_native.cpp','tests/fatfs_posix.cpp','src/cbm_diskimage.cpp','src/cbm_files.cpp','-o',exe],cwd=root,check=True)
 for kind in ('d64','d71','d80','d81','d82'):
  image=folder/('test.'+kind)
  subprocess.run([a.c1541,'-format','TEST,ID',kind,image],check=True,stdout=subprocess.DEVNULL)
  subprocess.run([exe,image],check=True,env=dict(os.environ,UBSAN_OPTIONS='halt_on_error=1',ASAN_OPTIONS='detect_leaks=0'))
  print('PASS',kind,flush=True)
