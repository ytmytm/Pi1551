#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare original/TCBM2SD game bootstraps at the same intro checkpoint."""
import argparse,json,statistics,subprocess,sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
for name in ('tcbm-root','vice-data','dos-rom','c1541','cart-rom'):p.add_argument('--'+name,type=Path,required=True)
p.add_argument('--game',choices=['giana_sisters','turbo_outrun'],required=True)
p.add_argument('--repeats',type=int,default=3);a=p.parse_args();assert a.repeats>0
out=root/'build/d64-benchmark'/a.game;out.mkdir(parents=True,exist_ok=True)
(out/'result.json').unlink(missing_ok=True)
checkpoint='e00e' if a.game=='giana_sisters' else 'a0c6'
results={};hashes=set()
for variant in ('original','tcbmfast'):
    image=a.tcbm_root/'Nowy folder/games'/(f'{a.game}/{a.game}.d64' if variant=='original' else f'{a.game}-tcbmfast.d64')
    trials=[];initial=[]
    for trial in range(a.repeats):
        label=f'benchmark-{a.game}-{variant}-{trial+1}'
        cmd=[sys.executable,root/'tools/test_d64_compat.py','--label',label,'--image',image,'--checkpoint',checkpoint]
        for name in ('vice-data','dos-rom','c1541','cart-rom'):cmd+=['--'+name,getattr(a,name.replace('-','_'))]
        with (out/f'{variant}-{trial+1}.log').open('w') as log:subprocess.run(cmd,check=True,stdout=log,stderr=subprocess.STDOUT)
        r=json.loads((root/'build/d64-compat'/label/'result.json').read_text())
        assert r['passed'] and r['execution_cycles']>0 and r['boot_load']['protocol']=='ramboard'
        hashes.add(r['application_sha256']);trials.append(r['execution_cycles']);initial.append(r['boot_load']['cycles'])
        print(a.game,variant,trial+1,r['execution_cycles'],flush=True)
    totals=[a+b for a,b in zip(initial,trials)]
    results[variant]=dict(cycles=trials,boot_load_cycles=initial,total_cycles=totals,median_total_cycles=statistics.median(totals),median_cycles=statistics.median(trials),image_sha256=r['image_sha256'],boot_sha256=r['boot_sha256'])
assert len(hashes)==1, 'Intro memory differs between original/patched or trials'
result=dict(passed=True,game=a.game,checkpoint=checkpoint,scope='SYS entry to intro; total_cycles also includes the preceding measured initial PRG LOAD',initial_loader='Parobek RAMBOard',application_sha256=hashes.pop(),results=results,speedup=results['original']['median_cycles']/results['tcbmfast']['median_cycles'],total_speedup=results['original']['median_total_cycles']/results['tcbmfast']['median_total_cycles'],cart_rom_sha256=r['cart_rom_sha256'],hardware_timing=False)
(out/'result.json').write_text(json.dumps(result,indent=2)+'\n');print(result,flush=True)
