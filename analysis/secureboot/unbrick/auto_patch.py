import os,termios,time,select,sys

LOG='/tmp/auto_patch.log'
log=open(LOG,'wb',buffering=0)
def w(b): log.write(b); sys.stdout.buffer.write(b); sys.stdout.buffer.flush()

fd=os.open('/dev/ttyUSB0',os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200; a[0]=a[1]=0
a[2]=termios.CS8|termios.CREAD|termios.CLOCAL; a[3]=0
a[6][termios.VMIN]=0;a[6][termios.VTIME]=0
termios.tcsetattr(fd,termios.TCSANOW,a)

def read_for(sec):
    end=time.time()+sec; buf=b''
    while time.time()<end:
        r,_,_=select.select([fd],[],[],0.1)
        if r:
            try: d=os.read(fd,8192)
            except OSError: d=b''
            if d: buf+=d; log.write(d)
    return buf

def send(s):
    os.write(fd,s.encode()+b'\r')
    w(b'\n>>> '+s.encode()+b'\n')

def cmd(s,wait=8,expect=None):
    send(s)
    out=read_for(wait)
    return out

# 1. wait for prompt (send CR every 0.7s, max 120s)
w(b'=== waiting for MStar prompt ===\n')
buf=b''; t0=time.time()
while time.time()-t0<150:
    os.write(fd,b'\r')
    time.sleep(0.7)
    r,_,_=select.select([fd],[],[],0.05)
    if r:
        try: d=os.read(fd,8192)
        except OSError: d=b''
        if d:
            log.write(d); buf+=d
            if b'MStar' in buf[-4000:]:
                w(b'\n=== PROMPT OK ===\n'); break
    # drain
    while True:
        r,_,_=select.select([fd],[],[],0)
        if not r: break
        try: d=os.read(fd,8192)
        except OSError: d=b''
        if d: log.write(d); buf+=d
else:
    w(b'\n=== NO PROMPT, abort ===\n'); sys.exit(1)

read_for(1)
seq=[
 ('estart',6),
 ('setenv ipaddr <DEVICE_IP>',3),
 ('setenv serverip <DEVICE_IP>',3),
 ('setenv netmask 255.255.255.0',3),
 ('setenv gatewayip <DEVICE_IP>',3),
 ('tftpboot 0x24000000 payload2.bin',30),
 ('mmc write.p.continue 0x24000000 cusdata 43FA8 3000',8),
 ('ext4ls mmc 0:19 /config/dataIndex',8),
]
for c,wt in seq:
    w(b'\n=== CMD: '+c.encode()+b' ===\n')
    cmd(c,wt)
w(b'\n=== DONE, resetting ===\n')
send('reset')
time.sleep(2)
os.close(fd)
