#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test private Turbo Outrun beyond both intros, through the loading map.

--diagnostic-map-patch changes one host RAM byte solely as a causal control.
--ack-delay changes only the native adapter's ACK timing. Neither is a fix
applied to the firmware or the source disk image.
"""
import argparse,hashlib,json,re,shutil,subprocess,time
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('image','vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--cart-rom',type=Path);p.add_argument('--label',required=True)
p.add_argument('--expect-hang',action='store_true');p.add_argument('--diagnostic-map-patch',action='store_true')
p.add_argument('--ack-delay',type=int,default=0)
p.add_argument('--byte-delay-us',type=int);a=p.parse_args()
assert a.ack_delay>=0 and (a.byte_delay_us is None or a.byte_delay_us>=0)
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/turbo-map'/a.label;work.mkdir(parents=True,exist_ok=True)
for name in ('result.json','key.txt'):(work/name).unlink(missing_ok=True)
source=a.image.resolve();original=hashlib.sha256(source.read_bytes()).hexdigest()
shutil.copyfile(source,work/'disk.d64')
for name,out in (('*','boot.prg'),('mh','mh.prg')):
    subprocess.run([a.c1541,work/'disk.d64','-read',name,work/out],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
raw=(work/'boot.prg').read_bytes();entry=int(re.search(rb'\x9e\s*(\d+)',raw[:256])[1])
env=dict(PI1551_TEST_ROOT=str(work),PI1551_TEST_DISK='disk.d64',PI1551_TEST_KEY_FILE=str(work/'key.txt'),PI1551_TEST_DRIVE_RAM=str(work/'drive-ram.bin'),PI1551_TEST_ROM=str(a.dos_rom.resolve()),PI1551_TEST_TRACE_HOOKS='1',PI1551_TEST_FAST_ACK_DELAY=str(a.ack_delay))
if a.byte_delay_us is not None:env['PI1551_TEST_FASTLOAD_BYTE_DELAY_US']=str(a.byte_delay_us)
s=Session(root/'build/vice-emulation/xplus4',a.vice_data,a.dos_rom,work,env,cart_rom=a.cart_rom)
def capture(name):
    s.command(f'screenshot "{work/(name+".png")}" 2')
    return s.memory(0,65536,name+'.bin')
def checkpoint(entry,address):
    s.command('delete');return s.run_until(entry,[address])
def space(sequence):
    (work/'key.txt').write_text(f'{sequence} 7 4\n')
try:
    if a.cart_rom:s.wait_cartridge()
    init=work/'init.prg';labels=work/'init.labels'
    subprocess.run(['acme','-f','cbm','-l',labels,'-o',init,root/'tests/vice/d64_bus_init.asm'],check=True)
    s.command(f'load "{init}" 0');checkpoint(0x800,read_symbols(labels)['finished'])
    assert s.memory(0x6f0,1)[0]==0xa5
    boot_load=s.load_boot('*',raw)
    checkpoint(entry,0xa0c6);capture('cracker-intro');print('cracker intro',flush=True)
    space(1);checkpoint(None,0x1d88);capture('game-intro');print('game intro',flush=True)
    space(2);checkpoint(None,0xe90f);capture('map-start');print('map start',flush=True)
    s.command('stopwatch reset')
    if a.diagnostic_map_patch:
        assert s.memory(0xe8dd,7)==bytes.fromhex('a59fc517d00160')
        s.command('> $e8e1 b0')
    checkpoint(None,0xe921);ram=capture('map-load-return')
    mh=(work/'mh.prg').read_bytes();start=int.from_bytes(mh[:2],'little')
    assert ram[start:start+len(mh)-2]==mh[2:],'MH payload differs from disk'
    registers=s.command('r');load_cycles=int(next(line for line in registers.splitlines() if line.startswith('.;')).split()[-1])
    at_return=dict(load_cycles=load_cycles,counter=ram[0xc1],route_cells=ram[0x18],load_page=ram[0x9f],drawn_page=ram[0x17])
    print('MH loaded exactly',at_return,flush=True)
    if a.expect_hang:
        assert ram[0xc1]==0
        s.command('delete');s.command('stopwatch reset')
        s.command('g');time.sleep(8);registers=s.command('r');after=capture('hang')
        assert after[0xc1]==0 and after[0x18]<140 and after[0x9f]==after[0x17]
        checkpoint(None,0xe921)
        result=dict(passed=False,reproduced_hang=True,at_return=at_return,after_wait=dict(counter=after[0xc1],route_cells=after[0x18],load_page=after[0x9f],drawn_page=after[0x17]))
    else:
        checkpoint(None,0x100d);capture('map-complete');print('map complete',flush=True)
        checkpoint(None,0x74c3);capture('title-after-map');print('title after map',flush=True)
        result=dict(passed=True,reproduced_hang=False,at_return=at_return)
    assert hashlib.sha256(source.read_bytes()).hexdigest()==original
    result.update(image_sha256=original,dos_rom_sha256=hashlib.sha256(a.dos_rom.read_bytes()).hexdigest(),cart_rom_sha256=hashlib.sha256(a.cart_rom.read_bytes()).hexdigest() if a.cart_rom else None,ack_delay=a.ack_delay,production_byte_delay_us=a.byte_delay_us,diagnostic_host_ram_patch=a.diagnostic_map_patch,boot_load=boot_load,hardware_timing=False)
    (work/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
finally:s.close()
