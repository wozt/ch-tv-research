import os,termios,time,select
PORT='/dev/ttyUSB0'; PAYLOAD='/tmp/MPOOL_orig.bin'; LOG='/tmp/uart_live.log'
fd=os.open(PORT,os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200
a[0]=a[1]=0; a[2]=termios.CS8|termios.CREAD|termios.CLOCAL; a[3]=0
a[6][termios.VMIN]=0; a[6][termios.VTIME]=0
termios.tcsetattr(fd,termios.TCSANOW,a)
log=open(LOG,'ab',buffering=0)
def L(b): log.write(b)
def rx(t=0.2):
    r,_,_=select.select([fd],[],[],t)
    if r:
        try: return os.read(fd,65536)
        except OSError: return b''
    return b''
def cmd(s,wait=0.5):
    os.write(fd,s.encode()+b'\r'); L(b'\n>>> '+s.encode()+b'\n'); time.sleep(wait)
    while rx(0.05): pass
def crc16(d):
    c=0
    for b in d:
        c^=b<<8
        for _ in range(8): c=((c<<1)^0x1021)&0xFFFF if c&0x8000 else (c<<1)&0xFFFF
    return c
def send_block(seq,data128):
    pkt=bytes([0x01,seq&0xFF,(~seq)&0xFF])+data128+crc16(data128).to_bytes(2,'big')
    for _ in range(15):
        os.write(fd,pkt)
        t0=time.time(); resp=b''
        while time.time()-t0<4:
            d=rx(0.2)
            if d: resp+=d; L(d)
            if b'\x06' in resp: return True
            if b'\x18' in resp: return False
    return False

L(b'\n===== YMODEM3 START =====\n')
cmd(''); time.sleep(1)
while rx(0.1): pass
cmd('loady 0x24000000')
data=open(PAYLOAD,'rb').read()
BS=128; nb=(len(data)+BS-1)//BS
data=data+b'\x1a'*(nb*BS-len(data))
# wait for first C, up to 60s, log everything
t0=time.time(); started=False; n=1
while time.time()-t0<60 and n<=nb:
    d=rx(0.5)
    if not d: continue
    L(d)
    if not started and b'C' in d:
        started=True
        print('C detected, sending',nb,'blocks',flush=True)
        # send block 1 immediately
        if send_block(1,data[0:BS]):
            n=2
        else:
            print('block1 fail'); break
    elif started and n<=nb:
        # continue sending remaining blocks (receiver ACKs each)
        if send_block(n,data[(n-1)*BS:n*BS]):
            n+=1
            if n>255: n=1 if n==256 else n  # wrap: after 255 comes 0-> we skip 0? ymodem allows 0
        else:
            print('block',n,'fail'); break
# after all blocks: EOT
if n>nb:
    for _ in range(4):
        os.write(fd,b'\xff\xd9\xd9'); time.sleep(0.6)
        d=rx(0.5); L(d)
    time.sleep(1)
    # now write commands
    writes=[('0x24000000','0','2000'),('0x24002000','5A000','1000'),
            ('0x24003000','69000','1000'),('0x24004000','F0000','1000'),
            ('0x24005000','382C000','1000'),('0x24006000','87F5000','3000')]
    for addr,off,sz in writes:
        cmd(f'mmc write.p.continue {addr} cusdata {off} {sz}')
        t0=time.time(); buf=b''
        while time.time()-t0<20:
            d=rx(0.4)
            if d: buf+=d; L(d)
            if b'<< MStar' in buf: break
        print('write',off,'->',buf[-80:],flush=True)
    cmd('ext4ls mmc 0:19 /config/dataIndex')
    t0=time.time(); buf=b''
    while time.time()-t0<20:
        d=rx(0.4)
        if d: buf+=d; L(d)
        if b'<< MStar' in buf: break
    print('73 present:', b'dataIndex_73' in buf,flush=True)
L(b'\n===== FLASH3 DONE =====\n')
