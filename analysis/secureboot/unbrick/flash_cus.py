import os,time,re
LOG='/tmp/uboot_session.log'
def send(c):
    fd=os.open('/tmp/ubcmd',os.O_WRONLY|os.O_NONBLOCK); os.write(fd,c.encode()+b'\n'); os.close(fd)
def size(): return os.path.getsize(LOG)
def wait_new(pat,mark,timeout):
    end=time.time()+timeout
    while time.time()<end:
        try: d=open(LOG,'rb').read()[mark:]
        except: d=b''
        if re.search(pat,d): return True
        time.sleep(0.3)
    return False
for i in range(41):
    f='cus_%02d'%i
    off=i*0x10000
    sz=0x2000000 if i<40 else 0x1400000
    m=size(); send('tftpboot 0x40000000 '+f); time.sleep(2)
    if not wait_new(rb'Bytes transferred = \d+',m,240):
        print(f+': TFTP TIMEOUT',flush=True); send('\x03'); time.sleep(3); continue
    time.sleep(1)
    m=size(); send('mmc write.p.continue 0x40000000 cusdata %X %X'%(off,sz)); time.sleep(2)
    ok=wait_new(rb'blocks written: OK',m,180)
    print(f+': '+('WRITE OK' if ok else 'WRITE ?'),flush=True)
print('DONE',flush=True)
