#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""KERNAL regression for DOS command/OPEN CR handling on FAT and native images."""
import argparse,json,subprocess
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
a=p.parse_args();out=root/'build/browser-text-vice';out.mkdir(parents=True,exist_ok=True)
(out/'result.json').unlink(missing_ok=True)
raw=b'\x00\x50'+bytes(range(129));(out/'check.prg').write_bytes(raw)
results=[]
for kind in ('fat','d71','d80','d81','d82'):
    for ending in range(3):
        work=out/f'{kind}-{ending}';work.mkdir(exist_ok=True)
        card=work/'card';card.mkdir(exist_ok=True)
        for f in card.iterdir():f.unlink()
        if kind=='fat':
            (card/'check').write_bytes(raw);(card/'other').write_bytes(raw)
        else:
            subprocess.run([a.c1541,'-format','text,01',kind,card/('TEST.'+kind.upper()),'-write',out/'check.prg','check','-write',out/'check.prg','other'],check=True,stdout=subprocess.DEVNULL)
        prg=work/'host.prg';labels=work/'host.labels'
        subprocess.run(['acme','-f','cbm',f'-DIMAGE_TYPE={0 if kind=="fat" else kind[1:]}',f'-DENDING={ending}','-l',labels,'-o',prg,root/'tests/vice/browser_text.asm'],check=True)
        s=Session(root/'build/vice-browser/xplus4',a.vice_data,a.dos_rom,work,dict(PI1551_TEST_ROOT=str(card)))
        try:
            s.command(f'load "{prg}" 0');s.run_until(0x2000,[read_symbols(labels)['finished']],seconds=30)
            marker=s.memory(0x700,3);assert marker[0]==0xa5,(kind,ending,marker.hex())
            assert s.memory(0x5000,129)==raw[2:]
            assert s.memory(0x5800,129)==raw[2:]
            listing=s.memory(0x6000,256)
            assert b'CHECK' in listing
            if kind=='fat':assert b'OTHER' not in listing
            results.append(dict(medium=kind,ending=ending,passed=True))
            print('PASS',kind,'CR variant',ending,flush=True)
        finally:s.close()
(out/'result.json').write_text(json.dumps(results,indent=2)+'\n')
