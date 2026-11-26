#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure complete D64 loads using VICE monitor cycle counters and byte checks."""
import argparse,hashlib,json,shutil,statistics,subprocess
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--cart-rom',type=Path)
p.add_argument('--mode',choices=['kernal','u0','70'],required=True)
p.add_argument('--label',required=True);p.add_argument('--repeats',type=int,default=3)
a=p.parse_args();assert a.repeats>0
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/d64-benchmark'/a.label;work.mkdir(parents=True,exist_ok=True)
(work/'result.json').unlink(missing_ok=True)
payload=bytes((i*31+7)&255 for i in range(16384));raw=b'\x00\x10'+payload
prg=work/'bench.prg';prg.write_bytes(raw);image=work/'source.d64';image.unlink(missing_ok=True)
subprocess.run([a.c1541,'-format','benchmark,01','d64',image,'-write',prg,'bench'],check=True,stdout=subprocess.DEVNULL)
wrapper=work/'host.prg';labels=work/'host.labels';mode={'kernal':0,'u0':1,'70':2}[a.mode]
subprocess.run(['acme','-f','cbm',f'-DMODE={mode}','-l',labels,'-o',wrapper,root/'tests/vice/d64_benchmark.asm'],check=True)
syms=read_symbols(labels);trials=[]
for trial in range(a.repeats):
    folder=work/str(trial+1);folder.mkdir(exist_ok=True);shutil.copyfile(image,folder/'disk.d64')
    env=dict(PI1551_TEST_ROOT=str(folder),PI1551_TEST_DISK='disk.d64',PI1551_TEST_ROM=str(a.dos_rom.resolve()))
    s=Session(root/'build/vice-emulation/xplus4',a.vice_data,a.dos_rom,folder,env,cart_rom=a.cart_rom)
    try:
        if a.cart_rom:s.wait_cartridge()
        else:s.run_until(None,[0xd90c]);s.command('delete')
        init=folder/'init.prg';init_labels=folder/'init.labels'
        subprocess.run(['acme','-f','cbm','-l',init_labels,'-o',init,root/'tests/vice/d64_bus_init.asm'],check=True)
        s.command(f'load "{init}" 0');s.run_until(0x800,[read_symbols(init_labels)['finished']]);s.command('delete')
        assert s.memory(0x6f0,1)[0]==0xa5
        s.command(f'load "{wrapper}" 0');s.command('> $0700 00')
        s.run_until(0x800,[syms['measure_start']]);s.command('delete');s.command('stopwatch reset')
        if a.cart_rom and a.mode=='kernal':
            cart=read_symbols(a.cart_rom.parent/('labels-'+a.cart_rom.stem.split('-')[-1]+'.txt'))
            path=s.run_until(None,[cart['hyparam_load'],cart['tcbm2sd_load'],cart['load_rom'],cart['HypaRAM_load']],seconds=1200)
            assert path==cart['hyparam_load' if a.dos_rom.stat().st_size==32768 else 'HypaRAM_load'] and s.memory(0xfb,1)[0]&3==2
            s.command('delete')
        hit=s.run_until(None,[syms['measure_done'],syms['failure_stop']],seconds=1200)
        registers=s.command('r');cycles=int(next(line for line in registers.splitlines() if line.startswith('.;')).split()[-1])
        assert hit==syms['measure_done'],s.memory(0x700,2).hex()
        assert s.memory(0x700,1)[0]==0xa5
        assert s.memory(0x1000,len(payload),'payload.bin')==payload
        log=(folder/'vice.log').read_text()
        if a.mode=='u0':assert 'HOOK transfer complete pc=c27e' in log
        if a.mode=='70':assert 'HOOK transfer complete pc=c143' in log
        trials.append(cycles);print(a.label,trial+1,cycles,flush=True)
    finally:s.close()
result=dict(passed=True,payload_bytes=len(payload),payload_sha256=hashlib.sha256(payload).hexdigest(),image_sha256=hashlib.sha256(image.read_bytes()).hexdigest(),drive_rom_sha256=hashlib.sha256(a.dos_rom.read_bytes()).hexdigest(),cart_rom_sha256=hashlib.sha256(a.cart_rom.read_bytes()).hexdigest() if a.cart_rom else None,mode=a.mode,cycles=trials,median_cycles=statistics.median(trials),min_cycles=min(trials),max_cycles=max(trials),cold_sessions=True,motor_spinup_skipped=True,host_screen_blank=True,host_irq_disabled=True,hardware_timing=False)
(work/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
