#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build both current Parobek cartridge ROMs from a read-only source snapshot."""
import argparse,hashlib,json,shutil,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--source',type=Path,required=True);a=p.parse_args();source=a.source.resolve()
out=root/'build/parobek-roms';out.mkdir(parents=True,exist_ok=True)
def hashes():
    return {str(f.relative_to(source)):hashlib.sha256(f.read_bytes()).hexdigest()
            for f in sorted(source.rglob('*')) if f.is_file() and 'bin' not in f.relative_to(source).parts and not f.name.startswith('labels-')}
before=hashes();built={}
with tempfile.TemporaryDirectory(prefix='source-',dir=out) as folder:
    work=Path(folder)/'src'
    shutil.copytree(source,work,ignore=shutil.ignore_patterns('bin','labels-*.txt','__pycache__'))
    (work/'bin').mkdir()
    subprocess.run(['python3','gen_sjl6510_luts.py'],cwd=work,check=True)
    for variant,number in (('via',2),('cpld',3)):
        subprocess.run(['acme',f'-Dburst={number}','-l',f'labels-{variant}.txt','burstcart.asm'],cwd=work,check=True)
        target=out/f'parobek-{variant}.bin';shutil.copyfile(work/'bin'/target.name,target)
        shutil.copyfile(work/f'labels-{variant}.txt',out/f'labels-{variant}.txt')
        assert target.stat().st_size==32768
        built[variant]=hashlib.sha256(target.read_bytes()).hexdigest()
assert before==hashes(),'Parobek source changed during build'
(out/'build.json').write_text(json.dumps(dict(source=str(source),source_unchanged=True,inputs_sha256=before,roms_sha256=built),indent=2)+'\n')
print(json.dumps(built,indent=2))
