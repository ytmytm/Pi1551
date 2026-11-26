#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check ROM %8/%9 and TCBM2SD U0> using actual emulated DEV output."""
import argparse,json,subprocess
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--label',required=True);a=p.parse_args()
assert Path(a.label).name==a.label and a.label not in ('.','..')
work=root/'build/d64-device'/a.label;work.mkdir(parents=True,exist_ok=True)
(work/'result.json').unlink(missing_ok=True)
(work/'check.prg').write_bytes(b'\x00\x50'+bytes(range(129)))
image=work/'disk.d64';image.unlink(missing_ok=True)
subprocess.run([a.c1541,'-format','device,01','d64',image,'-write',work/'check.prg','check'],check=True,stdout=subprocess.DEVNULL)
results=[]
for mode in (0,1):
    case=work/str(mode);case.mkdir(exist_ok=True)
    prg=case/'test.prg';labels=case/'test.labels'
    subprocess.run(['acme','-f','cbm',f'-DMODE={mode}','-l',labels,'-o',prg,root/'tests/vice/d64_device.asm'],check=True)
    env=dict(PI1551_TEST_ROOT=str(work),PI1551_TEST_DISK='disk.d64',PI1551_TEST_ROM=str(a.dos_rom.resolve()),PI1551_TEST_DYNAMIC_DEVICE='1',PI1551_TEST_DRIVE_RAM=str(case/'drive-ram.bin'))
    s=Session(root/'build/vice-emulation/xplus4',a.vice_data,a.dos_rom,case,env,second_drive=True)
    try:
        s.command(f'load "{prg}" 0');s.run_until(0x800,[read_symbols(labels)['finished']],seconds=30)
        marker=s.memory(0x700,1)[0];status=s.memory(0x4000,80)
        assert marker==0xa5, (mode,marker,status)
        log=(case/'vice.log').read_text()
        assert 'HOOK transfer complete pc=c27e' in log and 'HOOK transfer complete pc=c143' in log
        results.append(dict(command='U0>' if mode else '%9/%8',passed=True,rom_load_at_9_and_8=True,u0_at_9=True,tksa70_at_9=True,status=status.split(b'\r')[0].decode('latin1')))
    finally:s.close()
(work/'result.json').write_text(json.dumps(results,indent=2)+'\n');print(results)
