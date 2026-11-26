#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run Parobek's embedded browser and launch a PRG using fast directory and Parobek file loading."""
import argparse,hashlib,json,shutil,time
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('cart-rom','image','vice-data','dos-rom'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--label',required=True);a=p.parse_args()
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/d64-compat'/a.label;work.mkdir(parents=True,exist_ok=True)
source_hash=hashlib.sha256(a.image.read_bytes()).hexdigest()
shutil.copyfile(a.image,work/'disk.d64')
for name in ('key.txt','result.json'):(work/name).unlink(missing_ok=True)
env=dict(PI1551_TEST_ROOT=str(work),PI1551_TEST_DISK='disk.d64',PI1551_TEST_ROM=str(a.dos_rom.resolve()),PI1551_TEST_KEY_FILE=str(work/'key.txt'))
s=Session(root/'build/vice-emulation/xplus4',a.vice_data,a.dos_rom,work,env,cart_rom=a.cart_rom)
try:
    vector=s.wait_cartridge();before=s.memory(0x64c,0x9f,'resident-before.bin')
    s.command(r'keybuf sys1578\x0d')
    s.command('g');deadline=time.monotonic()+90
    while time.monotonic()<deadline:
        time.sleep(.5);screen=s.command('screen')
        if 'saved' in screen.lower() and 'boot.t2sd' in screen.lower():break
        s.command('g')
    else:raise RuntimeError('Embedded browser did not display fixture directory: '+screen)
    assert s.memory(0x32e,2,'vector-browser.bin')==vector.to_bytes(2,'little')
    assert s.memory(0x64c,0x9f,'resident-browser.bin')==before
    screen=s.command('screen');assert 'saved' in screen.lower(),screen
    s.command(f'screenshot "{work/"browser.png"}" 2');s.command('delete')
    labels=read_symbols(a.cart_rom.parent/('labels-'+a.cart_rom.stem.split('-')[-1]+'.txt'))
    (work/'key.txt').write_text('1 5 0\n')
    s.command('g');time.sleep(1);s.command('r')
    (work/'key.txt').write_text('2 0 1\n')
    s.run_until(None,[labels['myloadlow']]);s.command('delete')
    paths={labels['tcbm2sd_load']:'tcbm2sd',labels['hyparam_load']:'ramboard',labels['load_rom']:'rom'}
    hit=s.run_until(None,list(paths))
    assert s.memory(0xfb,1,'dispatch-bank.bin')[0]&3==2
    protocol=paths[hit];assert protocol=='ramboard',protocol
    s.command('delete')
    s.run_until(None,[0x2005])
    assert s.memory(0x710,1,'marker.bin')==b'\x5a'
    assert s.memory(0x32e,2,'vector-after.bin')==vector.to_bytes(2,'little')
    assert s.memory(0x64c,0x9f,'resident-after.bin')==before
    log=(work/'vice.log').read_text();assert log.count('HOOK transfer complete pc=c143')>=1
    assert hashlib.sha256(a.image.read_bytes()).hexdigest()==source_hash
    s.command(f'screenshot "{work/"launched.png"}" 2')
    result=dict(passed=True,cart_rom_sha256=hashlib.sha256(a.cart_rom.read_bytes()).hexdigest(),drive_rom_sha256=hashlib.sha256(a.dos_rom.read_bytes()).hexdigest(),image_sha256=source_hash,load_vector=vector,embedded_browser=True,fast_directory=True,fast_launch=True,file_protocol=protocol,resident_preserved=True,marker_0710='5a',hardware_timing=False)
    (work/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
finally:s.close()
