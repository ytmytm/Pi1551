#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Interleave Parobek RAMBOard LOAD with D64 U0/$70 transfers and compare bytes."""
import argparse,hashlib,json,subprocess
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('cart-rom','vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--label',required=True);a=p.parse_args()
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/d64-compat'/a.label;work.mkdir(parents=True,exist_ok=True)
large=b'\x01\x10'+bytes((i*17+3)&255 for i in range(56001))
saved=b'\x00\x50'+bytes((i*31+7)&255 for i in range(1025))
for name,data in (('large.prg',large),('saved.prg',saved),('tiny.prg',b'\x01\x10\0')):(work/name).write_bytes(data)
image=work/'disk.d64';image.unlink(missing_ok=True)
subprocess.run([a.c1541,'-format','cart-test,01','d64',image,'-write',work/'large.prg','large','-write',work/'saved.prg','saved',*[x for i in range(130) for x in ('-write',str(work/'tiny.prg'),f'extra{i:03}')]],check=True,stdout=subprocess.DEVNULL)
(work/'result.json').unlink(missing_ok=True)
labels=a.cart_rom.parent/('labels-'+a.cart_rom.stem.split('-')[-1]+'.txt')
env=dict(PI1551_TEST_ROOT=str(work),PI1551_TEST_DISK='disk.d64',PI1551_TEST_ROM=str(a.dos_rom.resolve()))
s=Session(root/'build/vice-emulation/xplus4',a.vice_data,a.dos_rom,work,env,cart_rom=a.cart_rom)
try:
    vector=s.wait_cartridge();resident=s.memory(0x64c,0x9f,'resident-before.bin')
    checks=[]
    for immediate,directory in ((1,0),(0,0),(0,1)):
        normal=s.load_boot('SAVED',saved,cart_labels=labels)
        assert normal['protocol']=='ramboard',normal
        prg=work/'fast.prg';symbols=work/'fast.labels'
        subprocess.run(['acme','-f','cbm','-DTRACK=0','-DSECTOR=0',f'-DIMMEDIATE={immediate}',f'-DDIRECTORY={directory}','-l',symbols,'-o',prg,root/'tests/vice/browser_fast.asm'],check=True)
        s.command(f'load "{prg}" 0');s.command('> $0700 00');s.command('stopwatch reset')
        s.run_until(0x800,[read_symbols(symbols)['finished']])
        registers=s.command('r');line=next(line for line in registers.splitlines() if line.startswith('.;'))
        cycles=int(line.split()[-1])
        status=s.memory(0x700,5)
        if status[0]!=0xa5:s.memory(0,65536,'failure-ram.bin')
        assert status[0]==0xa5,status.hex()
        end=int.from_bytes(s.memory(0x703,2),'little')
        received=s.memory(0x1000,end-0x1000)
        if directory:assert len(received)>4096 and b'EXTRA129' in received
        else:assert received==large
        checks.append(dict(immediate=bool(immediate),directory=bool(directory),bytes=len(received),fast_cycles=cycles,preceding_parobek_load=normal))
        s.command('delete')
    after=s.load_boot('SAVED',saved,cart_labels=labels);assert after['protocol']=='ramboard'
    assert s.memory(0x32e,2)==vector.to_bytes(2,'little')
    assert s.memory(0x64c,0x9f,'resident-after.bin')==resident
    log=(work/'vice.log').read_text();assert log.count('HOOK transfer complete pc=c143')>=2 and 'HOOK transfer complete pc=c27e' in log
    result=dict(passed=True,cart_rom_sha256=hashlib.sha256(a.cart_rom.read_bytes()).hexdigest(),drive_rom_sha256=hashlib.sha256(a.dos_rom.read_bytes()).hexdigest(),checks=checks,final_parobek_load=after,resident_preserved=True,hardware_timing=False,performance_comparison=False)
    (work/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
finally:s.close()
