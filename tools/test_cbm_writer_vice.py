#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write D71/D80/D81/D82 with production CbmWriter and validate via VICE."""
from pathlib import Path
import argparse,os,re,subprocess,tempfile
root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser();parser.add_argument('--vice',required=True);args=parser.parse_args()
vice=Path(args.vice);c1541=vice.parent/'c1541'
if not c1541.is_file():raise SystemExit(f'c1541 not found next to {vice}')
with tempfile.TemporaryDirectory(prefix='p1551-cbm-writer-') as folder:
    folder=Path(folder);helper=folder/'writer'
    flags=['-std=c++17','-O2','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(root/'src')]
    subprocess.run(['g++',*flags,str(root/'tests/cbm_writer_file.cpp'),str(root/'src/cbm_files.cpp'),'-o',helper],check=True)
    expected={'PWRITE':bytes((i*17+3)&255 for i in range(1025)),'SWRITE':bytes((i*29+5)&255 for i in range(509)),'UWRITE':b'\x09'}
    suffix={'PWRITE':'','SWRITE':',s','UWRITE':',u'}
    for kind in ('d71','d80','d81','d82'):
        image=folder/f'test.{kind}'
        subprocess.run([c1541,'-format','TEST,ID',kind,image],check=True,stdout=subprocess.DEVNULL)
        subprocess.run([helper,image],check=True,env=dict(os.environ,UBSAN_OPTIONS='halt_on_error=1',ASAN_OPTIONS='detect_leaks=0'))
        listing=subprocess.check_output([c1541,image,'-list'],text=True)
        free=re.search(r'(?m)^(\d+) blocks free\.',listing)
        if not free or int(subprocess.check_output([helper,image,'--free']))!=int(free[1]):
            raise SystemExit(f'{kind}: BAM free count differs from c1541')
        checked=subprocess.run([c1541,image,'-validate','-list'],check=True,text=True,stdout=subprocess.PIPE).stdout
        for name,data in expected.items():
            target=folder/f'{kind}-{name}.bin';subprocess.run([c1541,image,'-read',name.lower()+suffix[name],target],check=True,stdout=subprocess.DEVNULL)
            if target.read_bytes()!=data:raise SystemExit(f'{kind} {name}: payload mismatch')
            if name.lower() not in checked.lower():raise SystemExit(f'{kind} {name}: missing from directory')
        if 'extra8' not in checked.lower():raise SystemExit(f'{kind}: directory did not extend past its first eight slots')
        subprocess.run([helper,image,'--edit'],check=True,env=dict(os.environ,UBSAN_OPTIONS='halt_on_error=1',ASAN_OPTIONS='detect_leaks=0'))
        edited=subprocess.check_output([c1541,image,'-list'],text=True).lower()
        edited_free=re.search(r'(?m)^(\d+) blocks free\.',edited)
        if not edited_free or int(edited_free[1])!=int(free[1])+3 or '"renamed"' not in edited or '"pwrite"' in edited or '"swrite"' in edited:
            raise SystemExit(f'{kind}: unexpected directory or BAM after R/S')
        validated=subprocess.check_output([c1541,image,'-validate','-list'],text=True)
        validated_free=re.search(r'(?m)^(\d+) blocks free\.',validated)
        if not validated_free or validated_free[1]!=edited_free[1]:
            raise SystemExit(f'{kind}: c1541 validation changed the BAM free count')
        target=folder/f'{kind}-renamed.bin'
        subprocess.run([c1541,image,'-read','renamed',target],check=True,stdout=subprocess.DEVNULL)
        if target.read_bytes()!=expected['PWRITE']:raise SystemExit(f'{kind}: rename changed file contents')
        subprocess.run([helper,image,'--damage'],check=True)
        oracle=folder/f'oracle.{kind}';oracle.write_bytes(image.read_bytes())
        subprocess.run([c1541,oracle,'-validate'],check=True,stdout=subprocess.DEVNULL)
        subprocess.run([helper,image,'--validate'],check=True)
        if image.read_bytes()!=oracle.read_bytes():
            raise SystemExit(f'{kind}: V differs from c1541 on BAM, directory or file data')
        for mode,dos in (('quick','n:quick'),('full','n:formatted,nw')):
            status=subprocess.check_output([c1541,oracle,'-@',dos],text=True)
            if not re.search(r'(?m)^00[, ]',status):
                raise SystemExit(f'{kind}: c1541 {dos} failed: {status}')
            subprocess.run([helper,image,f'--{mode}-format'],check=True)
            if image.read_bytes()!=oracle.read_bytes():
                raise SystemExit(f'{kind}: {mode} format differs from c1541')
        if kind in ('d71','d81'):
            formatted=image.read_bytes()
            blocks=len(formatted)//256
            image.write_bytes(formatted+bytes([5])*blocks)
            subprocess.run([helper,image,'--full-format'],check=True)
            if image.read_bytes()!=formatted+bytes([1])*blocks:
                raise SystemExit(f'{kind}: full format did not reset the error map')
        print(f'PASS {kind.upper()} write, rename, scratch and byte-exact c1541 validate and format')
