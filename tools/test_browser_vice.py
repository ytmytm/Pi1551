#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the production Pi1551 browser with real Plus/4 KERNAL in VICE."""
import argparse,os,re,socket,subprocess,time,json
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--vice-data',type=Path,required=True);p.add_argument('--dos-rom',type=Path,required=True);p.add_argument('--c1541',type=Path,required=True);p.add_argument('--emulation',action='store_true');p.add_argument('--track-sector-only',action='store_true');p.add_argument('--skip-fast',action='store_true');p.add_argument('--formats',nargs='+',default=['fat','d71','d80','d81','d82']);p.add_argument('--micro-prg',type=Path);p.add_argument('--picture',type=Path,action='append',default=[]);a=p.parse_args()
if a.emulation:a.formats=['d64']
out=root/('build/d64-emulation-io-'+a.dos_rom.stem if a.emulation else 'build/browser-ts' if a.track_sector_only else 'build/browser-io');out.mkdir(parents=True,exist_ok=True)
results=[]
for kind in a.formats:
 work=out/kind;work.mkdir(exist_ok=True);card=work/'card';card.mkdir(exist_ok=True)
 for f in card.iterdir():f.unlink()
 large=b'\x00\x10'+bytes((i*13+9)&255 for i in range(56001));largepath=work/'large.prg';largepath.write_bytes(large)
 tiny=work/'tiny.prg';tiny.write_bytes(b'\x00\x10X')
 if kind!='fat':subprocess.run([a.c1541,'-format','BROWSER,ID',kind,card/('TEST.'+kind.upper())],check=True,stdout=subprocess.DEVNULL)
 if kind=='fat':
  (card/'LARGE').write_bytes(large)
  for i in range(130):(card/f'extra{i:03}').write_bytes(tiny.read_bytes())
 else:
  subprocess.run([a.c1541,card/('TEST.'+kind.upper()),'-write',largepath,'large',*[item for i in range(130) for item in ('-write',str(tiny),f'extra{i:03}')]],check=True,stdout=subprocess.DEVNULL)
 for picture in a.picture:
  if kind=='fat':(card/picture.name).write_bytes(picture.read_bytes())
  else:subprocess.run([a.c1541,card/('TEST.'+kind.upper()),'-write',picture,picture.name.lower()],check=True,stdout=subprocess.DEVNULL)
 if a.emulation:
  original=work/'original.prg';original.write_bytes(b'\x00\x50'+bytes((i*31+7)&255 for i in range(1025)))
  subprocess.run([a.c1541,card/('TEST.'+kind.upper()),'-write',original,'saved'],check=True,stdout=subprocess.DEVNULL)
 prg=work/'host.prg';subprocess.run(['acme','-f','cbm','-DIMAGE_TYPE='+('0' if kind=='fat' or a.emulation else kind[1:]),'-o',prg,root/('tests/vice/d64_rom_io.asm' if a.emulation else 'tests/vice/browser_io.asm')],check=True)
 with socket.socket() as port_socket:port_socket.bind(('127.0.0.1',0));port=port_socket.getsockname()[1]
 cmd=[root/('build/vice-emulation/xplus4' if a.emulation else 'build/vice-browser/xplus4'),'-default','-directory',a.vice_data,'-console','+sound','-warp','+trapdevice8','-drive8type','1551','-drive8truedrive','-drive8ram8000','-dos1551',a.dos_rom,'-remotemonitor','-remotemonitoraddress',f'ip4://127.0.0.1:{port}']
 log=(work/'vice.log').open('w');proc=subprocess.Popen(list(map(str,cmd)),env=dict(os.environ,PI1551_TEST_ROOT=str(card),PI1551_TEST_DISK='TEST.'+kind.upper(),PI1551_TEST_ROM=str(a.dos_rom.resolve()),PI1551_TEST_LOWERCASE='1' if a.micro_prg else '0'),stdout=log,stderr=subprocess.STDOUT)
 transcript=[]
 try:
  deadline=time.monotonic()+30
  while True:
   try:sock=socket.create_connection(('127.0.0.1',port),timeout=.2);break
   except OSError:
    if proc.poll() is not None or time.monotonic()>deadline:raise RuntimeError('VICE startup failed: '+str(work/'vice.log'))
    time.sleep(.05)
  def monitor(cmd):
   token=0x15510000+len(transcript);sock.sendall((cmd+'\n'+('' if cmd.startswith('g') else f'print ${token:x}\n')).encode());data=b''
   if not cmd.startswith('g'):
    limit=time.monotonic()+10
    while True:
     if time.monotonic()>limit:raise RuntimeError('monitor timeout '+cmd+' '+repr(data[-200:]))
     sock.settimeout(.5)
     try:part=sock.recv(65536)
     except socket.timeout:continue
     if not part:raise RuntimeError('monitor disconnected')
     data+=part;normalized=data.replace(b'\r',b'')
     if b'\t'+str(token).encode()+b'\n' in normalized and re.search(rb'\([A-Za-z0-9]+:\$[0-9a-fA-F]+\) $',normalized):break
   reply=data.decode(errors='replace');transcript.append(dict(command=cmd,output=reply));return reply
  time.sleep(.5)
  payload=bytes((i*31+7)&255 for i in range(1025));source=work/'source.prg';source.write_bytes(b'\x00\x50'+payload)
  monitor(f'load "{prg}" 0');monitor(f'load "{source}" 0');monitor('g $2000')
  deadline=time.monotonic()+(300 if a.emulation else 120);previous=None
  while time.monotonic()<deadline:
   time.sleep(.5);reply=monitor('m $0700 $0702');match=re.search(r'>C:0700\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})\s+([0-9a-fA-F]{2})',reply)
   if not match:raise RuntimeError('cannot parse stage '+reply)
   stage=int(match[1],16)
   if stage!=previous:print(kind,'stage',hex(stage),flush=True);previous=stage
   if stage==0xa5:break
   if stage==0xff:raise RuntimeError('KERNAL error '+match[2]+' at stage '+match[3])
   monitor('g')
  else:raise RuntimeError('watchdog at stage '+str(previous))
  def memory(addr,size):
   path=work/f'memory-{addr:x}.bin';monitor('bank ram');monitor(f'bsave "{path}" 0 ${addr:04x} ${addr+size-1:04x}');monitor('bank default');return path.read_bytes()
  assert memory(0x5800,len(payload))==payload,'SAVE/LOAD bytes differ'
  if not a.emulation:assert memory(0x6e0,9)==b'ONE\rTWO\r!','PRINT#/INPUT# channel continuation failed'
  listing=memory(0x6000,6000);assert b'SAVED' in listing and (a.emulation or b'PRINTED' in listing),'directory missing files'
  modes=[] if a.skip_fast else [(1,0,0,0),(0,0,0,0),(0,1,0,0)]
  if kind!='fat':
   def sectors(t):
    if kind=='d81':return 40
    if kind in ('d64','d71'):
     t=(t-1)%35+1;return 21 if t<18 else 19 if t<25 else 18 if t<31 else 17
    t=(t-1)%77+1;return 29 if t<40 else 27 if t<54 else 25 if t<65 else 23
   dt,ds=(40,3) if kind=='d81' else (18,1) if kind in ('d64','d71') else (39,1)
   off=256*(sum(sectors(t) for t in range(1,dt))+ds)
   raw=(card/('TEST.'+kind.upper())).read_bytes();track,sector=raw[off+3:off+5]
   if a.track_sector_only:modes=[]
   if not a.skip_fast:modes.append((1,0,track,sector))
  for immediate,directory,track,sector in modes:
   fastprg=work/'fast.prg'
   subprocess.run(['acme','-f','cbm',f'-DTRACK={track}',f'-DSECTOR={sector}',f'-DIMMEDIATE={immediate}',f'-DDIRECTORY={directory}','-o',fastprg,root/'tests/vice/browser_fast.asm'],check=True)
   monitor(f'load "{fastprg}" 0');monitor('> $0700 00');monitor('g $0800')
   deadline=time.monotonic()+120
   while time.monotonic()<deadline:
    time.sleep(.5);reply=monitor('m $0700 $0704')
    match=re.search(r'>C:0700\s+([0-9a-fA-F]{2})',reply)
    if match and int(match[1],16)==0xa5:break
    if match and int(match[1],16)==0xff:raise RuntimeError('fast OPEN failed: '+reply)
    monitor('g')
   else:raise RuntimeError(f'fast watchdog {kind} immediate={immediate} directory={directory}')
   end=int.from_bytes(memory(0x703,2),'little');received=memory(0x1000,end-0x1000)
   if directory:assert len(received)>4096 and b'EXTRA129' in received,'fast directory truncated'
   else:assert received==large,'large fastload mismatch'
   print('PASS',kind,'fast',immediate,directory,len(received),'bytes','TS' if track else '',flush=True)
  if a.emulation:
   # Repeat ordinary ROM I/O after all hooks: a lost JSR frame or bus owner
   # leaves this LOAD hung even when the fast payload itself was correct.
   monitor(f'load "{prg}" 0');monitor('> $0700 00');monitor('g $2000')
   deadline=time.monotonic()+300
   while time.monotonic()<deadline:
    time.sleep(.5);reply=monitor('m $0700 $0702')
    if re.search(r'>C:0700\s+a5',reply,re.I):break
    assert not re.search(r'>C:0700\s+ff',reply,re.I), 'ROM LOAD after fast transfer failed: '+reply
    monitor('g')
   else:raise RuntimeError('ROM LOAD after fast transfer watchdog')
   assert memory(0x5800,len(payload))==payload
   assert b'EXTRA129' in memory(0x6000,6000)
   print('PASS d64 ordinary ROM LOAD after fast transfers',flush=True)
  if a.micro_prg:
   def run_to(addr,stops):
    monitor('delete')
    for stop in stops:monitor(f'break ${stop:04x}')
    monitor(f'g ${addr:04x}')
    limit=time.monotonic()+120
    while time.monotonic()<limit:
     time.sleep(.5);reply=monitor('r')
     for stop in stops:
      if re.search(r'^.;'+format(stop,'04x')+r'\s',reply,re.I|re.M):return stop
     monitor('g')
    raise RuntimeError(f'Micro Illustrator checkpoint missed at {addr:04x}')
   monitor(f'load "{a.micro_prg.resolve()}" 0')
   run_to(0x1068,(0x822d,));run_to(0x8232,(0x9391,))
   # Exercise the application's own SAVE, index, LOAD and Delete routines.
   monitor('> $c7b3 04');monitor('> $c7b6 54 45 53 54')
   assert run_to(0xaaf9,(0xab88,0xab82))==0xab88,'Micro SAVE failed'
   if kind=='fat':saved=next(f for f in card.iterdir() if f.name.upper()=='PIC.TEST').read_bytes()
   else:
    target=work/'saved-picture.prg';target.unlink(missing_ok=True)
    subprocess.run([a.c1541,card/('TEST.'+kind.upper()),'-read','pic.test',target],check=True,stdout=subprocess.DEVNULL);saved=target.read_bytes()
   assert len(saved)==10022,'Micro picture size'
   run_to(0xa8b0,(0xaa19,))
   count=memory(0xc782,1)[0]
   assert count and b'TEST' in memory(0x1000,16*count),'Micro saved picture missing from index'
   for name,data in [('TEST',saved)]+[(picture.name.split('.',1)[1].upper(),picture.read_bytes()) for picture in a.picture]:
    monitor('> $c7b3 '+format(len(name),'02x'));monitor('> $c7b6 '+' '.join(format(v,'02x') for v in name.encode()))
    monitor('fill $10dc $37ff $00')
    assert run_to(0xaa9b,(0xaada,0xaa19))==0xaada,'Micro KERNAL LOAD failed'
    assert memory(0x10dc,len(data)-2)==data[2:],'Micro picture payload mismatch'
    assert run_to(0xaada,(0xadaa,0xaa88))==0xaa88,'Micro rejected picture header/end address'
   monitor('> $c7b3 04');monitor('> $c7b6 54 45 53 54');run_to(0xaba3,(0xabac,))
   run_to(0xa8b0,(0xaa19,));count=memory(0xc782,1)[0]
   final_index=memory(0x1000,16*count) if count else b''
   assert b'TEST' not in final_index,'Micro deleted picture remains in index'
   for picture in a.picture:assert picture.name.split('.',1)[1].upper().encode() in final_index,'Micro sample missing from index'
   print('PASS',kind,'Micro Illustrator save/index/load/delete and sample pictures',flush=True)
  results.append(dict(format=kind,passed=True,fast_tested=not a.skip_fast,micro_illustrator_tested=bool(a.micro_prg),sample_pictures_tested=len(a.picture),checks=(['KERNAL LOAD 1025 bytes before and after fast transfers','full ROM and fast directory','U0 filename','TKSA $70 filename','U0 track/sector'] if a.emulation else ['KERNAL SAVE/LOAD 1025 bytes','OPEN/PRINT#/CLOSE','OPEN/CHRIN/CLOSE','UNLISTEN/UNTALK channel continuation','directory']),hardware_timing=False,filesystem='POSIX FatFs adapter'))
  print('PASS',kind,flush=True)
 finally:
  (work/'monitor.json').write_text(json.dumps(transcript,indent=2)+'\n');proc.terminate()
  try:proc.wait(timeout=3)
  except subprocess.TimeoutExpired:proc.kill();proc.wait()
  log.close()
(out/('results-'+'-'.join(a.formats)+'.json')).write_text(json.dumps(results,indent=2)+'\n')
