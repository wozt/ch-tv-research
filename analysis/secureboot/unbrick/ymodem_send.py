import os,termios,select,time,sys
PORT='/dev/ttyUSB0'; PAYLOAD='/tmp/MPOOL_orig.bin'
fd=os.open(PORT,os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200
a[0]=a[1]=0; a[2]=termios.CS8|termios.CREAD|termios.CLOCAL; a[3]=0
a[6][termios.VMIN]=0; a[6][termios.VTIME]=0
termios.tcsetattr(fd,termios.TCSANOW,a)
def rx(t=0.3):
    r,_,_=select.select([fd],[],[],t)
    if r:
        try: return os.read(fd,65536)
        except OSError: return b''
    return b''
def crc16(d):
    c=0
    for b in d:
        c^=b<<8
        for _ in range(8): c=((c<<1)^0x1021)&0xFFFF if c&0x8000 else (c<<1)&0xFFFF
    return c
def send_block(seq,data):
    pkt=bytes([0x01,seq&0xFF,(~seq)&0xFF])+data+crc16(data).to_bytes(2,'big')
    for _ in range(20):
        os.write(fd,pkt)
        t0=time.time()
        while time.time()-t0<3:
            d=rx(0.3)
            if b'\x06' in d: return True
            if b'\x18' in d or b'\x15' in d: return False
    return False
data=open(PAYLOAD,'rb').read()
BS=128; nb=(len(data)+BS-1)//BS
data=data+b'\x1a'*(nb*BS-len(data))
# send loady command first
os.write(fd,b'loady 0x24000000\r')
time.sleep(1); rx(0.5)
print('waiting for C...',flush=True)
t0=time.time(); got=False
while time.time()-t0<60:
    d=rx(0.5)
    if b'C' in d: got=True; break
    os.write(fd,b'\x18')  # CAN to resync
if not got: print('no C'); sys.exit(1)
print('C received, sending',nb,'blocks',flush=True)
n=1; fails=0
while n<=nb:
    blk=data[(n-1)*BS:n*BS]
    if send_block(n,blk):
        n+=1; fails=0
        if n%500==0: print('block',n,'/',nb,flush=True)
    else:
        fails+=1
        if fails>5: print('too many fails at',n); sys.exit(1)
        time.sleep(0.2)
# EOT
for _ in range(6):
    os.write(fd,b'\xff\xd9\xd9'); time.sleep(0.5)
    rx(0.3)
print('DONE - all blocks sent',flush=True)
