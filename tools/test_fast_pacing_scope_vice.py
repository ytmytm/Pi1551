#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare default and disabled fast-read pacing on SD and in a D81 image."""
import argparse,json,subprocess
from pathlib import Path
from vice_session import Session,read_symbols
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
a=p.parse_args();out=root/'build/fast-pacing-scope';out.mkdir(parents=True,exist_ok=True)
(out/'result.json').unlink(missing_ok=True)
raw=b'\x00\x50'+bytes((i*13+9)&255 for i in range(2049));(out/'large.prg').write_bytes(raw)
results=[]
for medium in ('fat','d81'):
    for delay in (0,None):
        for immediate in (0,1):
            work=out/f'{medium}-{delay}-{immediate}';work.mkdir(exist_ok=True)
            card=work/'card';card.mkdir(exist_ok=True)
            if medium=='fat':(card/'LARGE').write_bytes(raw)
            else:
                image=card/'TEST.D81';image.unlink(missing_ok=True)
                subprocess.run([a.c1541,'-format','scope,01','d81',image,'-write',out/'large.prg','large'],check=True,stdout=subprocess.DEVNULL)
            prg=work/'fast.prg';labels=work/'fast.labels'
            subprocess.run(['acme','-f','cbm',f'-DIMMEDIATE={immediate}','-DDIRECTORY=0','-l',labels,'-o',prg,root/'tests/vice/browser_fast.asm'],check=True)
            symbols=read_symbols(labels);env=dict(PI1551_TEST_ROOT=str(card))
            if delay is not None:env['PI1551_TEST_FASTLOAD_BYTE_DELAY_US']=str(delay)
            s=Session(root/'build/vice-browser/xplus4',a.vice_data,a.dos_rom,work,env)
            try:
                if medium!='fat':
                    mount=work/'mount.asm';mount_prg=work/'mount.prg';mount_labels=work/'mount.labels'
                    mount.write_text('''*=$0800
 lda #name_end-name : ldx #<name : ldy #>name : jsr $ffbd
 lda #15 : ldx #8 : ldy #15 : jsr $ffba : jsr $ffc0
 lda #15 : jsr $ffc3
finished: jmp finished
name: !text "CD:TEST.D81"
name_end:
''')
                    subprocess.run(['acme','-f','cbm','-l',mount_labels,'-o',mount_prg,mount],check=True)
                    s.command(f'load "{mount_prg}" 0');s.run_until(0x800,[read_symbols(mount_labels)['finished']]);s.command('delete')
                s.command(f'load "{prg}" 0');s.run_until(0x800,[symbols['next']]);s.command('delete');s.command('stopwatch reset')
                s.run_until(None,[symbols['transfer_done']]);registers=s.command('r')
                cycles=int(next(line for line in registers.splitlines() if line.startswith('.;')).split()[-1])
                assert s.memory(0x1000,len(raw))==raw
                results.append(dict(medium=medium,override_us=delay,mode='U0' if immediate else '$70',cycles=cycles,bytes=len(raw)))
                print(results[-1],flush=True)
            finally:s.close()
for medium in ('fat','d81'):
    for mode in ('U0','$70'):
        pair=[r for r in results if r['medium']==medium and r['mode']==mode]
        disabled,default=pair
        if medium=='fat':assert abs(default['cycles']-disabled['cycles'])<1024,pair
        else:assert default['cycles']>disabled['cycles']+50000,pair
(out/'result.json').write_text(json.dumps(dict(passed=True,checks=results),indent=2)+'\n')
