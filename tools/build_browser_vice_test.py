#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Relink existing VICE read-only with the production Pi1551 browser backend."""
import argparse,subprocess,hashlib,json
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--vice-build',type=Path,required=True);p.add_argument('--emulation',action='store_true');a=p.parse_args()
build=a.vice_build.resolve();source=(build/'../vice/src').resolve()
original_hash=hashlib.sha256((build/'src/xplus4').read_bytes()).hexdigest()
out=root/('build/vice-emulation' if a.emulation else 'build/vice-browser');out.mkdir(parents=True,exist_ok=True)
flags=['-O2','-g','-std=c++11','-DRPI3=1','-DPI1551_NATIVE_TCBM_TEST','-Wno-int-to-pointer-cast','-ffunction-sections','-fdata-sections','-I'+str(root/'src'),'-I'+str(root/'uspi/include')]
if a.emulation:flags+=['-DPI1551_TEST_EMULATION']
objects=[]
for name in ['tests/vice/browser_backend.cpp','tests/fatfs_posix.cpp','tests/rtc_i2c_native.cpp','src/tcbm_commands.cpp','src/tcbm_bus.cpp','src/tcbm2sd_protocol.cpp','src/commands_base.cpp','src/cbm_diskimage.cpp','src/cbm_files.cpp','src/DiskImage.cpp','src/gcr.cpp','src/prot.cpp','src/options.cpp','src/m6523.cpp']+(['src/Pi1551.cpp','src/Drive1551.cpp','src/m6502.cpp','src/Pi1551FastHooks.cpp'] if a.emulation else []):
 obj=out/(Path(name).stem+'.o');objects.append(obj)
 subprocess.run(['g++',*flags,'-c',root/name,'-o',obj],check=True)
obj=out/'lz.o';objects.append(obj);subprocess.run(['gcc','-O2','-c',root/'src/lz.c','-o',obj],check=True)
obj=out/'bridge.o';objects.append(obj)
subprocess.run(['gcc','-O2','-DHAVE_CONFIG_H',*['-I'+str(f) for f in (build/'src',source,source/'drive',source/'core',source/'core/rtc',source/'lib/p64')],'-c',root/'tests/vice/bridge.c','-o',obj],check=True)
wrappers=['drivecpu_execute','drivecpu_reset','drivecpu_trigger_reset','file_system_attach_disk','file_system_detach_disk','f_sync']
mk=out/'relink.mk'
mk.write_text('include '+str(build/'src/Makefile')+'\n.PHONY: pi1551-browser\npi1551-browser:\n\t$(CCLD) $(AM_CFLAGS) $(CFLAGS) $(xplus4_LDFLAGS) $(LDFLAGS) -Wl,--gc-sections -o '+str(out/'xplus4')+' $(xplus4_OBJECTS) '+' '.join(map(str,objects))+' '+' '.join('-Wl,--wrap='+n for n in wrappers)+' $(xplus4_LDADD) $(LIBS)\n')
subprocess.run(['make','-f',mk,'pi1551-browser'],cwd=build/'src',check=True)

assert hashlib.sha256((build/'src/xplus4').read_bytes()).hexdigest()==original_hash, 'Original VICE executable changed'

tracked_sources=['src/tcbm_commands.cpp','src/tcbm_commands.h','src/tcbm_bus.cpp','src/tcbm_bus.h','src/commands_base.cpp','src/commands_base.h','src/cbm_diskimage.cpp','src/cbm_diskimage.h','src/cbm_files.cpp','src/cbm_files.h','tests/vice/browser_backend.cpp','tests/vice/bridge.c']
if a.emulation:tracked_sources+=['src/Pi1551FastHooks.cpp','src/Pi1551FastHooks.h','src/Pi1551.cpp','src/Drive1551.cpp','src/DiskImage.cpp','src/m6502.cpp','src/m6502.h']
(out/'build.json').write_text(json.dumps(dict(original_vice_sha256=original_hash,original_vice_unchanged=True,sources_sha256={name:hashlib.sha256((root/name).read_bytes()).hexdigest() for name in tracked_sources},executable_sha256=hashlib.sha256((out/'xplus4').read_bytes()).hexdigest(),hardware_timing=False),indent=2)+'\n')
