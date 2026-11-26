#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise private BOOT.T2SD listing, keyboard selection and fast file launch."""
import argparse,json,subprocess,sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('boot-t2sd','vice-data','dos-rom','c1541'):p.add_argument('--'+name,type=Path,required=True)
a=p.parse_args();work=root/'build/d64-browser-fixture';work.mkdir(parents=True,exist_ok=True)
image=work/'browser.d64';image.unlink(missing_ok=True)
app=work/'target.prg'
subprocess.run(['acme','-f','cbm','-o',app,root/'tests/vice/d64_browser_target.asm'],check=True)
subprocess.run([a.c1541,'-format','browser,01','d64',image,'-write',a.boot_t2sd,'boot.t2sd','-write',app,'saved'],check=True)
cmd=[sys.executable,root/'tools/test_d64_compat.py','--label','boot-t2sd-launch','--image',image,'--boot','boot.t2sd','--checkpoint','1b6f','--key','5,0','--key','0,1','--after-checkpoint','2005']
for name in ('vice-data','dos-rom','c1541'):cmd+=['--'+name,getattr(a,name.replace('-','_'))]
subprocess.run(cmd,check=True)
result=root/'build/d64-compat/boot-t2sd-launch'
assert json.loads((result/'result.json').read_text())['passed']
assert (result/'ram.bin').read_bytes()[0x710]==0x5a
assert (result/'vice.log').read_text().count('HOOK transfer complete pc=c143')>=2
print('PASS BOOT.T2SD: full directory, matrix Down/Return, TKSA $70 load and BASIC RUN')
