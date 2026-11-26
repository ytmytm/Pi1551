# SPDX-License-Identifier: GPL-3.0-or-later
"""Headless VICE monitor session with a bounded, recorded command protocol."""
import json,os,re,socket,subprocess,time
from pathlib import Path
def read_symbols(path):
    return {name:int(value,16) for name,value in re.findall(
        r'^\s*(\w+)\s*=\s*\$([0-9a-f]+)',Path(path).read_text(),re.I|re.M)}
class Session:
    def __init__(self,exe,data,rom,work,env=None,second_drive=False,cart_rom=None):
        self.work=Path(work);self.work.mkdir(parents=True,exist_ok=True);self.transcript=[]
        with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
        cmd=[exe,'-default','-directory',data,'-console','+sound','-warp','+trapdevice8','-drive8type','1551','-drive8truedrive','-drive8ram8000','-dos1551',rom,'-remotemonitor','-remotemonitoraddress',f'ip4://127.0.0.1:{port}']
        if cart_rom:cmd+=['-burstcart','0','-c1',cart_rom,'-keybuf','3']
        if second_drive:cmd+=['-drive9type','1551','-drive9truedrive']
        self.log=(self.work/'vice.log').open('w');self.process=subprocess.Popen(list(map(str,cmd)),env=dict(os.environ,**(env or {})),stdout=self.log,stderr=subprocess.STDOUT)
        limit=time.monotonic()+30
        while True:
            try:self.sock=socket.create_connection(('127.0.0.1',port),timeout=.2);break
            except OSError:
                if self.process.poll() is not None or time.monotonic()>limit:raise RuntimeError('VICE startup failed')
                time.sleep(.05)
        self.sock.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
    def wait_cartridge(self,seconds=30):
        """Require the LOAD vector installed by startup option 3, before test code."""
        limit=time.monotonic()+seconds
        while time.monotonic()<limit:
            reply=self.command('m $032e $032f')
            m=re.search(r'>C:032e\s+([0-9a-f]{2})\s+([0-9a-f]{2})',reply,re.I)
            if m:
                vector=int(m[1],16)+256*int(m[2],16)
                if 0x640<=vector<0x6eb:
                    self.command('g');time.sleep(.25);self.command('r')
                    self.memory(0x640,0xab,'parobek-resident.bin')
                    return vector
            self.command('g');time.sleep(.25)
        raise RuntimeError('Parobek did not install its LOAD vector: '+reply)
    def load_boot(self,name,raw,basic=False,cart_labels=None,seconds=600):
        """Use real LOAD, record cartridge dispatch and stop exactly at its return."""
        root=Path(__file__).resolve().parents[1]
        encoded=bytes(b-32 if 0x61<=b<=0x7a else b for b in name.encode('latin1'))
        (self.work/'boot-name.bin').write_bytes(encoded)
        wrapper=self.work/'boot-load.prg';labels=self.work/'boot-load.labels'
        subprocess.run(['acme','-f','cbm',f'-DSECONDARY={0 if basic else 1}',
                        '-l',labels,'-o',wrapper,root/'tests/vice/d64_boot_load.asm'],
                       cwd=self.work,check=True)
        finished=read_symbols(labels)['finished']
        self.command(f'load "{wrapper}" 0')
        self.command('stopwatch reset')
        dispatch=None
        if cart_labels:
            syms=read_symbols(cart_labels)
            self.run_until(0x800,[syms['myloadlow']],seconds)
            self.command('delete')
            paths={syms['tcbm2sd_load']:'tcbm2sd',syms['hyparam_load']:'ramboard',
                   syms['HypaRAM_load']:'1551-upload',
                   syms['load_rom']:'rom'}
            hit=self.run_until(None,list(paths),seconds)
            bank=self.memory(0xfb,1,'cart-dispatch-bank.bin')[0]
            assert bank&3==2, 'Dispatch breakpoint was not in cartridge C1'
            dispatch=paths[hit]
            self.command('delete')
            self.run_until(None,[finished],seconds)
        else:self.run_until(0x800,[finished],seconds)
        registers=self.command('r')
        line=re.search(r'^.;[0-9a-f]{4}\s+.+',registers,re.I|re.M)
        cycles=int(line[0].split()[-1])
        marker=self.memory(0x6f0,4,'boot-load-status.bin')
        assert marker[0]==0xa5, 'LOAD failed: '+marker.hex()
        address=0x1001 if basic else int.from_bytes(raw[:2],'little')
        loaded=self.memory(address,len(raw)-2,'boot-loaded.bin')
        assert loaded==raw[2:], 'Initial LOAD payload differs from disk file'
        self.command('delete')
        return dict(protocol=dispatch or 'kernal',cycles=cycles,bytes=len(loaded),
                    status=marker.hex(),load_address=address)
    def command(self,cmd):
        assert '\n' not in cmd and '\r' not in cmd
        token=0x15510000+len(self.transcript);running=cmd=='g' or cmd.startswith('g ')
        self.sock.sendall((cmd+'\n'+('' if running else f'print ${token:x}\n')).encode());data=b''
        if not running:
            limit=time.monotonic()+15
            while True:
                if time.monotonic()>limit:raise RuntimeError('monitor timeout: '+cmd+' '+repr(data[-200:]))
                self.sock.settimeout(.5)
                try:chunk=self.sock.recv(65536)
                except socket.timeout:continue
                if not chunk:raise RuntimeError('monitor disconnected')
                data+=chunk;normalized=data.replace(b'\r',b'')
                if b'\t'+str(token).encode()+b'\n' in normalized and re.search(rb'\([A-Za-z0-9]+:\$[0-9a-fA-F]+\) $',normalized):break
        result=data.decode(errors='replace')
        if cmd=='r':(self.work/'last-registers.txt').write_text(result)
        self.transcript.append(dict(command=cmd,output=result));return result
    def memory(self,address,size,name=None):
        target=self.work/(name or f'memory-{address:04x}.bin')
        self.command('bank ram');self.command(f'bsave "{target}" 0 ${address:04x} ${address+size-1:04x}');self.command('bank default');return target.read_bytes()
    def run_until(self,entry,checkpoints,seconds=600):
        for addr in checkpoints:self.command(f'break ${addr:04x}')
        self.command('g' if entry is None else f'g ${entry:04x}');limit=time.monotonic()+seconds
        while time.monotonic()<limit:
            time.sleep(.5);reply=self.command('r')
            for addr in checkpoints:
                if re.search(r'^.;'+format(addr,'04x')+r'\s',reply,re.I|re.M):return addr
            self.command('g')
        raise RuntimeError('checkpoint watchdog: '+repr(checkpoints)+' '+reply)
    def close(self):
        (self.work/'monitor.json').write_text(json.dumps(self.transcript,indent=2)+'\n')
        self.process.terminate()
        try:self.process.wait(timeout=3)
        except subprocess.TimeoutExpired:self.process.kill();self.process.wait()
        self.log.close();self.sock.close()
