import os,termios,time,select
fd=os.open('/dev/ttyUSB0',os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200; a[0]=a[1]=0; a[2]=termios.CS8|termios.CREAD|termios.CLOCAL; a[3]=0
a[6][termios.VMIN]=0;a[6][termios.VTIME]=0
termios.tcsetattr(fd,termios.TCSANOW,a)
log=open('/tmp/uart_live.log','wb',buffering=0)
inp='/tmp/uart_in.txt'; open(inp,'a').close()
ino=os.stat(inp).st_ino; pos=os.stat(inp).st_size
lastcr=0
while True:
    now=time.time()
    # auto-CR only if flag file exists
    if os.path.exists('/tmp/uart_autocr') and now-lastcr>0.5:
        try: os.write(fd,b'\r')
        except OSError: pass
        lastcr=now
    try:
        st=os.stat(inp)
        if st.st_ino!=ino: ino=st.st_ino; pos=0
        if st.st_size>pos:
            with open(inp,'rb') as f:
                f.seek(pos); data=f.read()
            pos=st.st_size
            for line in data.split(b'\n'):
                line=line.rstrip(b'\r')
                if line.strip():
                    os.write(fd,line+b'\r')
                    log.write(b'\n>>> '+line+b'\n')
    except OSError: pass
    r,_,_=select.select([fd],[],[],0.05)
    if r:
        try: data=os.read(fd,8192)
        except OSError: data=b''
        if data: log.write(data)
