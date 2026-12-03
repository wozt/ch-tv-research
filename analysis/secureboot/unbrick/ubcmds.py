import os,termios,select,time,re,threading
fd=os.open('/dev/ttyUSB0',os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200; a[0]=a[1]=0; a[2]=termios.CS8|termios.CREAD|termios.CLOCAL; a[3]=0; a[6][termios.VMIN]=0; a[6][termios.VTIME]=0
termios.tcsetattr(fd,termios.TCSANOW,a)
log=open('/tmp/uboot_session.log','ab',buffering=0)
fifo_fd=os.open('/tmp/ubcmd',os.O_RDWR|os.O_NONBLOCK)
spam_until=[0.0]
def spammer():
    while True:
        if time.time()<spam_until[0]:
            try: os.write(fd,b'\r')
            except OSError: pass
            time.sleep(0.02)
        else:
            time.sleep(0.1)
def pump(t):
    end=time.time()+t
    while time.time()<end:
        r,_,_=select.select([fd],[],[],0.05)
        if r:
            try:d=os.read(fd,65536)
            except OSError:return b''
            if d:
                log.write(d)
                if re.search(rb'Hit any key|autoboot',d):
                    spam_until[0]=time.time()+12
threading.Thread(target=spammer,daemon=True).start()
while True:
    pump(0.2)
    try:
        cmd=os.read(fifo_fd,4096)
        if cmd:
            os.write(fd,cmd if cmd.endswith(b'\n') else cmd+b'\n')
            time.sleep(0.1); pump(4.0)
    except OSError: pass
