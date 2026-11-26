#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Production D64/GCR and decoded sector bridge with ASan/UBSan."""
import os,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='pi1551-gcr-sector-') as folder:
    folder=Path(folder);flags=['-O1','-g','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections']
    subprocess.run(['gcc',*flags,'-c','src/lz.c','-o',folder/'lz.o'],cwd=root,check=True)
    subprocess.run(['g++','-std=c++11',*flags,'-fno-omit-frame-pointer','-DRPI3=1','-Wno-int-to-pointer-cast','-Isrc','-Iuspi/include','tests/disk_native.cpp','tests/fatfs_posix.cpp','src/DiskImage.cpp','src/gcr.cpp','src/prot.cpp','src/cbm_diskimage.cpp','src/cbm_files.cpp',folder/'lz.o','-Wl,--gc-sections','-o',folder/'disk'],cwd=root,check=True)
    subprocess.run([folder/'disk',folder/'test.d64'],check=True,env=dict(os.environ,UBSAN_OPTIONS='halt_on_error=1',ASAN_OPTIONS='detect_leaks=0'))
