# SPDX-License-Identifier: GPL-3.0-or-later
"""Headless VICE monitor session with a bounded, recorded command protocol."""
import json,os,re,socket,subprocess,time
from pathlib import Path
class Session:
    def __init__(self,exe,data,rom,work,env=None,second_drive=False):
        self.work=Path(work);self.work.mkdir(parents=True,exist_ok=True);self.transcript=[]
        with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
        cmd=[exe,'-default','-directory',data,'-console','+sound','-warp','+trapdevice8','-drive8type','1551','-drive8truedrive','-drive8ram8000','-dos1551',rom,'-remotemonitor','-remotemonitoraddress',f'ip4://127.0.0.1:{port}']
        if second_drive:cmd+=['-drive9type','1551','-drive9truedrive']
        self.log=(self.work/'vice.log').open('w');self.process=subprocess.Popen(list(map(str,cmd)),env=dict(os.environ,**(env or {})),stdout=self.log,stderr=subprocess.STDOUT)
        limit=time.monotonic()+30
        while True:
            try:self.sock=socket.create_connection(('127.0.0.1',port),timeout=.2);break
            except OSError:
                if self.process.poll() is not None or time.monotonic()>limit:raise RuntimeError('VICE startup failed')
                time.sleep(.05)
        self.sock.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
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
