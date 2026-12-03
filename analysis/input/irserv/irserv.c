// irserv - IR remote grab+proxy daemon for CHiQ U43H7L (future custom menu).
// Runs ON the TV (ARM, static). Grabs /dev/input/event0 via EVIOCGRAB so the
// stock UI (tvos) receives NOTHING from the real remote, then re-injects
// every event through a /dev/uinput virtual device so tvos keeps working
// normally - EXCEPT the Netflix key (KEY_PAGEUP, scancode 0x40bf58), which
// toggles the dfb2i interactive mire overlay instead of being forwarded.
//
// Usage: irserv [options]
//   device              real IR evdev node (default /dev/input/event0)
//   -m, --mire PATH     mire binary (default /Customer/dfb2i)
//   -k, --key N         keycode that toggles the mire (default 104=KEY_PAGEUP=Netflix)
//   -n, --dry-run       proxy only, do not launch/kill mire
//   -l, --ldpath PATH   LD_LIBRARY_PATH for the mire child
//   -h, --help          this help
//
// Restore stock: kill irserv (SIGTERM) - grab released on close, uinput
// device destroyed. All stock keys work again instantly.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <linux/input.h>
#include <linux/uinput.h>

#define BITS_PER_LONG (sizeof(unsigned long)*8)
#define BITS_TO_LONGS(n) (((n)+BITS_PER_LONG-1)/BITS_PER_LONG)

static volatile sig_atomic_t stop=0;
static void onsig(int s){(void)s;stop=1;}

static int irfd=-1, uifd=-1;
static pid_t mire_pid=-1;
static volatile int mire_active=0; /* while set, all keys are swallowed (stock muted) */
static const char*mire_path="/Customer/dfb2i";
static const char*keyfile="/tmp/irserv_key"; /* last pressed keycode, read by dfb2i */
static int menu_key=104; /* KEY_PAGEUP = Netflix button */
static int dry_run=0;
static char ldpath[1024]="/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS";

static void logmsg(const char*fmt,...){
    va_list ap;va_start(ap,fmt);
    char buf[512];vsnprintf(buf,sizeof buf,fmt,ap);va_end(ap);
    fprintf(stderr,"[irserv] %s\n",buf);fflush(stderr);
}

/* forward one event: uinput events are injected by writing input_event
   structs to the /dev/uinput CONTROL fd (uifd), not the event node */
static void uinject(unsigned int type,unsigned int code,int value){
    if(uifd<0)return;
    struct input_event ev;
    memset(&ev,0,sizeof ev);
    struct timeval tv;gettimeofday(&tv,NULL);
    ev.input_event_sec=tv.tv_sec;ev.input_event_usec=tv.tv_usec;
    ev.type=type;ev.code=code;ev.value=value;
    if(write(uifd,&ev,sizeof ev)<0 && errno!=EAGAIN)
        logmsg("uinject write: %s",strerror(errno));
}

/* record the last pressed keycode for the interactive mire (dfb2i).
   Atomic tmp+rename so the reader never sees a partial write. */
static void record_key(int code){
    char tmp[64],buf[32];
    snprintf(tmp,sizeof tmp,"%s.tmp",keyfile);
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd<0)return;
    int n=snprintf(buf,sizeof buf,"%d\n",code);
    if(write(fd,buf,n)>0){fsync(fd);close(fd);rename(tmp,keyfile);}
    else close(fd);
}

/* toggle the mire: kill if running, spawn if not */
static void toggle_mire(void){
    if(dry_run){logmsg("menu key (dry-run)");return;}
    if(mire_pid>0){
        if(kill(mire_pid,SIGTERM)==0){
            int st;waitpid(mire_pid,&st,0);
            logmsg("mire stopped (pid %d)",mire_pid);
        }else logmsg("kill mire: %s",strerror(errno));
        mire_pid=-1;mire_active=0;
        return;
    }
    pid_t p=fork();
    if(p<0){logmsg("fork: %s",strerror(errno));return;}
    if(p==0){
        /* child: run the mire overlay, DLID1 = 720p60, infinite */
        int dn=open("/tmp/dfb2i.log",O_WRONLY|O_CREAT|O_TRUNC,0644);
        if(dn>=0){dup2(dn,1);dup2(dn,2);}
        setenv("LD_LIBRARY_PATH",ldpath,1);
        execl(mire_path,"dfb2i","--time","0","--dlid","1",(char*)NULL);
        execl(mire_path,"dfb2i","0","0","1",(char*)NULL);
        _exit(127);
    }
    mire_pid=p;mire_active=1;
    logmsg("mire started (pid %d) - stock IR muted",p);
}

/* create uinput virtual keyboard cloning the IR device's key bits,
   then locate the new /dev/input/eventN node by sysfs name */
static int setup_uinput(int irfd){
    /* uinput is a loadable module: at early boot /dev/uinput may not exist.
       mknod it ourselves - open() then triggers request_module() and the
       node appears once the module loads. Critical: the virtual device must
       exist BEFORE tvos scans /dev/input at ~3-4s after boot. */
    for(int t=0;t<40;t++){
        uifd=open("/dev/uinput",O_WRONLY|O_NONBLOCK);
        if(uifd>=0)break;
        if(errno==ENOENT){
            mknod("/dev/uinput",S_IFCHR|0666,makedev(10,223));
        }
        usleep(100000);
    }
    if(uifd<0){perror("open /dev/uinput");return -1;}
    struct uinput_setup usetup;
    memset(&usetup,0,sizeof usetup);
    /* distinct name REQUIRED: tvos dedupes input devices by name - a clone
       of "MStar Smart TV IR Receiver" makes it ignore our device entirely.
       Verified: only "irserv-remote" gets opened by tvos at scan time. */
    snprintf(usetup.name,sizeof usetup.name,"irserv-remote");
    usetup.id.bustype=BUS_USB;usetup.id.vendor=0x0001;usetup.id.product=0x0001;
    if(ioctl(uifd,UI_DEV_SETUP,&usetup)<0){perror("UI_DEV_SETUP");return -1;}
    if(ioctl(uifd,UI_SET_EVBIT,EV_KEY)<0){perror("UI_SET_EVBIT KEY");return -1;}
    ioctl(uifd,UI_SET_EVBIT,EV_MSC); /* IR scancode - tvos needs it */
    ioctl(uifd,UI_SET_EVBIT,EV_REP);
    ioctl(uifd,UI_SET_MSCBIT,MSC_SCAN); /* code 0x04 carries the raw IR scancode */
    /* KEY bitmap strategy: tvos's DirectFB input drivers classify devices by
       EVIOCGBIT popcounts. A full clone of event0 lands in the same class as
       the real IR receiver -> first match (event0) wins the IR slot and our
       device falls through to the generic KEYBOARD path (KP1 shows as "1").
       A sparse bitmap (only the remote's own keycodes) targets a different
       device class, hopefully a free IR slot. IRSERV_FULLKEYS=1 restores the
       old clone-everything behaviour. */
    if(getenv("IRSERV_FULLKEYS")){
        unsigned long kbits[BITS_TO_LONGS(KEY_CNT)+1];
        memset(kbits,0,sizeof kbits);
        if(ioctl(irfd,EVIOCGBIT(EV_KEY,sizeof kbits),kbits)<0)
            logmsg("EVIOCGBIT EV_KEY: %s",strerror(errno));
        for(int k=0;k<KEY_CNT;k++)
            if(kbits[k/BITS_PER_LONG]&(1UL<<(k%BITS_PER_LONG)))
                ioctl(uifd,UI_SET_KEYBIT,k);
    }else{
        /* every keycode the physical remote can emit (see analysis/ir_keymap.md) */
        static const unsigned short keys[]={
            2,3,4,5,6,7,8,9,10,11,          /* KEY_1..KEY_0 */
            28,                            /* KEY_ENTER */
            63,                            /* KEY_F5      P.MODE  */
            73,79,82,                      /* KEY_KP9/1/0 settings,SOURCE,Prime */
            86,89,                         /* KEY_102ND/RO >>|, |<< */
            103,104,105,106,108,109,       /* arrows, PAGEUP/PAGEDOWN apps */
            113,114,115,116,               /* MUTE, VOL-, VOL+, POWER */
            119,128,167,168,159,207,       /* PAUSE,STOP,RECORD,REWIND,FWD,PLAY */
            158,174,                       /* KEY_BACK, KEY_EXIT */
            358,365,392,395,               /* INFO, EPG, AUDIO, LIST */
            398,399,400,401,               /* RED GREEN YELLOW BLUE */
            402,403,                       /* CH+ CH- */
            466,468,469,471                /* FN_F1 I/II, FN_F3 MENU, FN_F4 USB, FN_F6 Browser */
        };
        for(unsigned i=0;i<sizeof keys/sizeof keys[0];i++)
            ioctl(uifd,UI_SET_KEYBIT,keys[i]);
    }
    if(ioctl(uifd,UI_DEV_CREATE)<0){perror("UI_DEV_CREATE");return -1;}
    /* the new /dev/input/eventN appears by itself; events are injected
       via writes to uifd, no need to open the node */
    return 0;
}

int main(int argc,char**argv){
    const char*dev="/dev/input/event0";
    for(int i=1;i<argc;i++){
        const char*a=argv[i];
        if(a[0]!='-'){dev=a;continue;}
        if(!strcmp(a,"-h")||!strcmp(a,"--help")){
            printf("usage: %s [device] [--mire PATH] [--key N] [--dry-run] [--ldpath PATH]\n",argv[0]);
            return 0;
        }else if(!strcmp(a,"-m")||!strcmp(a,"--mire"))mire_path=argv[++i];
        else if(!strcmp(a,"-k")||!strcmp(a,"--key"))menu_key=atoi(argv[++i]);
        else if(!strcmp(a,"-n")||!strcmp(a,"--dry-run"))dry_run=1;
        else if(!strcmp(a,"-l")||!strcmp(a,"--ldpath"))snprintf(ldpath,sizeof ldpath,"%s",argv[++i]);
        else{fprintf(stderr,"unknown arg: %s\n",a);return 1;}
    }
    signal(SIGINT,onsig);signal(SIGTERM,onsig);signal(SIGPIPE,SIG_IGN);

    /* retry opening the IR node: driver may probe slightly after we start */
    for(int t=0;t<30;t++){
        irfd=open(dev,O_RDONLY|O_NONBLOCK);
        if(irfd>=0)break;
        usleep(100000);
    }
    if(irfd<0){perror("open ir device");return 1;}
    if(ioctl(irfd,EVIOCGRAB,1)<0){
        /* another irserv already owns the grab - exit so the caller's
           respawn loop just retries later */
        logmsg("EVIOCGRAB: %s",strerror(errno));
        close(irfd);return 1;
    }

    if(setup_uinput(irfd)<0){close(irfd);return 1;}
    logmsg("proxying all keys except code %d (Netflix) -> uinput",menu_key);

    struct input_event ev;
    memset(&ev,0,sizeof ev);
    int nev=0;
    while(!stop){
        ssize_t r=read(irfd,&ev,sizeof ev);
        if(r<0){
            if(errno==EAGAIN||errno==EWOULDBLOCK){usleep(2000);continue;}
            if(errno==EINTR)continue;
            logmsg("read: %s",strerror(errno));break;
        }
        if(r!=sizeof ev)continue;
        /* reap mire child if it exited on its own -> resume stock forwarding */
        if(mire_pid>0){
            int st;
            if(waitpid(mire_pid,&st,WNOHANG)==mire_pid){
                logmsg("mire exited (status %d) - stock IR restored",st);
                mire_pid=-1;mire_active=0;
            }
        }
        /* remember last pressed key for the interactive mire (value 1=press,
           2=autorepeat; releases value 0 are ignored) */
        if(ev.type==EV_KEY && ev.value>=1)
            record_key((int)ev.code);
        if(ev.type==EV_KEY && ev.code==(unsigned)menu_key){
            if(ev.value==1)toggle_mire();
            continue; /* swallow press/repeat/release of the menu key */
        }
        /* while the custom program runs, stock gets NOTHING */
        if(mire_active)continue;
        /* forward everything: KEY, SYN, MSC (raw scancode) - faithful clone */
        if(ev.type==EV_KEY||ev.type==EV_SYN||ev.type==EV_MSC||ev.type==EV_REP)
            uinject(ev.type,ev.code,ev.value);
        nev++;
    }
    if(uifd>=0){ioctl(uifd,UI_DEV_DESTROY);close(uifd);}
    if(mire_pid>0)kill(mire_pid,SIGTERM);
    close(irfd); /* releases EVIOCGRAB */
    logmsg("bye (%d events proxied)",nev);
    return 0;
}
