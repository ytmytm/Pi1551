#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Boot a private D64 fixture through the real Pi1551 model and record checkpoints."""
import argparse,hashlib,json,os,re,shutil,subprocess,time
from pathlib import Path
from vice_session import Session
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('image','vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--cart-rom',type=Path);p.add_argument('--kernal-boot',action='store_true');p.add_argument('--second-drive',action='store_true',help='Enable empty stock unit 9 for original GEOS device probes');p.add_argument('--label',required=True);p.add_argument('--boot',default='*');p.add_argument('--entry',type=lambda x:int(x,16));p.add_argument('--checkpoint',type=lambda x:int(x,16),action='append',default=[]);p.add_argument('--seconds',type=int,default=600);p.add_argument('--no-hooks',action='store_true');p.add_argument('--stock-vice',type=Path);p.add_argument('--key',action='append',default=[],help='Physical matrix row,col after first checkpoint');p.add_argument('--after-checkpoint',type=lambda x:int(x,16));a=p.parse_args()
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/d64-compat'/a.label;work.mkdir(parents=True,exist_ok=True)
source=a.image.resolve();source_hash=hashlib.sha256(source.read_bytes()).hexdigest()
image=work/'disk.d64';shutil.copyfile(source,image)
for name in ('key.txt','result.json','ram.bin','screen.png','monitor.json','last-registers.txt','drive-ram.bin'):
    (work/name).unlink(missing_ok=True)
boot=work/'boot.prg';boot.unlink(missing_ok=True)
subprocess.run([a.c1541,image,'-read',a.boot,boot],check=True,stdout=subprocess.DEVNULL)
raw=boot.read_bytes();entry=a.entry;basic=entry is None and raw[6]!=0x9e
if entry is None and not basic:
    m=re.search(rb'\x9e\s*(\d+)',raw[:256]);assert m,'Supply --entry for a non-SYS boot program';entry=int(m[1])
env=dict(PI1551_TEST_ROOT=str(work),PI1551_TEST_DISK='disk.d64',PI1551_TEST_KEY_FILE=str(work/'key.txt'),PI1551_TEST_DRIVE_RAM=str(work/'drive-ram.bin'),PI1551_TEST_ROM=str(a.dos_rom.resolve()))
if a.no_hooks:env['PI1551_TEST_NO_HOOKS']='1'
exe=a.stock_vice or root/'build/vice-emulation/xplus4'
s=Session(exe,a.vice_data,a.dos_rom,work,env,second_drive=a.second_drive,cart_rom=a.cart_rom)
try:
    cart_vector=s.wait_cartridge() if a.cart_rom else None
    if a.stock_vice:
        s.command(f'attach "{image}" 8');s.command('g');time.sleep(3);s.command('r')
    time.sleep(.5)
    init=work/'bus-init.prg';subprocess.run(['acme','-f','cbm','-o',init,root/'tests/vice/d64_bus_init.asm'],check=True)
    s.command(f'load "{init}" 0');s.command('g $0800')
    deadline=time.monotonic()+45
    while time.monotonic()<deadline:
        time.sleep(.5);reply=s.command('m $06f0 $06f1')
        if re.search(r'>C:06f0\s+a5',reply,re.I):break
        if re.search(r'>C:06f0\s+ff',reply,re.I):raise RuntimeError('KERNAL bus init failed: '+reply)
        s.command('g')
    else:raise RuntimeError('KERNAL bus init watchdog')
    status=s.memory(0x400,60,'initial-status.bin');print('DOS status',repr(status),flush=True)
    boot_load=None
    if a.cart_rom or a.kernal_boot:
        labels=a.cart_rom.parent/('labels-'+a.cart_rom.stem.split('-')[-1]+'.txt') if a.cart_rom else None
        boot_load=s.load_boot(a.boot,raw,basic,cart_labels=labels,seconds=a.seconds)
        print('BOOT LOAD',boot_load,flush=True)
    else:s.command(f'load "{boot}" 0')
    if basic:
        address=0x1001;end=address+len(raw)-2
        relocated=work/'basic.prg';relocated.write_bytes(bytes((1,16))+raw[2:])
        if not boot_load:s.command(f'load "{relocated}" 0')
        stub=work/'relink.prg';stub.write_bytes(bytes.fromhex('0009 20 18 88 4c 7e 86'))
        s.command(f'load "{stub}" 0')
        s.command('> $002b '+f'{address&255:02x} {address>>8:02x} '+f'{end&255:02x} {end>>8:02x} '*3)
        s.command('g $0900');time.sleep(.5);s.command('r')
        print('BASIC RUN',s.command(r'keybuf run\x0d'),flush=True);entry=None
    execution_cycles=None
    if a.checkpoint:
        s.command('stopwatch reset')
        hit=s.run_until(entry,a.checkpoint,a.seconds)
        execution_cycles=int(next(line for line in s.command('r').splitlines() if line.startswith('.;')).split()[-1])
    else:
        s.command('g' if entry is None else f'g ${entry:04x}');time.sleep(min(a.seconds,50));hit=None
        print(s.command('r'),flush=True)
    if a.key:
        assert a.checkpoint, '--key requires an initial checkpoint'
        s.command('delete')
        for sequence,key in enumerate(a.key,1):
            row,col=map(int,key.split(','));assert 0<=row<8 and 0<=col<8
            (work/'key.txt').write_text(f'{sequence} {row} {col}\n')
            s.command('g');time.sleep(1);s.command('r')
        if a.after_checkpoint:hit=s.run_until(None,[a.after_checkpoint],a.seconds)
        else:s.command('g');time.sleep(25);print(s.command('r'),flush=True)
    print(s.command('screen'),flush=True)
    s.command(f'screenshot "{work/"screen.png"}" 2')
    memory=s.memory(0,65536,'ram.bin')
    assert hashlib.sha256(source.read_bytes()).hexdigest()==source_hash, 'Source fixture changed'
    result=dict(passed=bool(a.checkpoint),checkpoint=hit,entry=entry,hooks=not bool(a.no_hooks or a.stock_vice),backend='stock-vice' if a.stock_vice else 'pi1551',image_sha256=source_hash,boot_sha256=hashlib.sha256(raw).hexdigest(),application_sha256=hashlib.sha256(memory[0x4000:0x8000]).hexdigest(),hardware_timing=False,cart_rom_sha256=hashlib.sha256(a.cart_rom.read_bytes()).hexdigest() if a.cart_rom else None,cart_load_vector=cart_vector,boot_load=boot_load,execution_cycles=execution_cycles,second_drive=a.second_drive,physical_keys=a.key,post_input_checkpoint=a.after_checkpoint)
    (work/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
finally:s.close()
