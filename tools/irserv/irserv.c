// irserv - IR remote sniff+grab daemon for CHiQ U43H7L (future custom menu).
// SNIFF MODE (2026-12-29): event0 is left UNGRABBED so tvos reads the real
// remote natively - the stock key path (mufirkeymap) always works, no
// uinput/keymap/directfbrc dependency. EVIOCGRAB is taken ONLY while a
// bound program or PSO session runs, muting stock; keys still reach the
// overlays via /tmp/irserv_key and the session socket. The grab is
// released the moment the last bound child exits.
//
// Bindings file (default /Customer/irserv_keys.json), flat JSON object:
//   {"104": "/Customer/dfb2i --time 0 --dlid 1", "109": "/Customer/foo"}
//   key = evdev keycode (decimal), value = command line (whitespace-split
//   argv, no quoting). The file is re-read on EVERY bound-key press, so it
//   can be edited live; running children keep their pid across reloads and
//   bindings removed from the file have their child killed.
//   Known app keys: Netflix=104, YouTube=109, Browser=471, PrimeVideo=82.
//   If the file is missing, a built-in default maps Netflix(104)->dfb2i.
//
// Usage: irserv [options]
//   device              real IR evdev node (default /dev/input/event0)
//   -j, --json PATH     bindings file (default /Customer/irserv_keys.json)
//   -n, --dry-run       proxy only, do not launch/kill programs
//   -l, --ldpath PATH   LD_LIBRARY_PATH for child processes
//   -h, --help          this help
//
// Restore stock: kill irserv (SIGTERM) - grab released on close, uinput
// device destroyed. All stock keys work again instantly.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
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
#include "../uartlog/uartlog.h"
#include <linux/uinput.h>
#ifdef PSO_SESSION
#include "../pso-menu/config.h"
#include <sys/socket.h>
#endif

extern char **environ;

#define BITS_PER_LONG (sizeof(unsigned long)*8)
#define BITS_TO_LONGS(n) (((n)+BITS_PER_LONG-1)/BITS_PER_LONG)
#define MAX_BIND 16

static volatile sig_atomic_t stop=0;
static void onsig(int s){(void)s;stop=1;}

static int irfd=-1, uifd=-1;
static volatile int mire_active=0; /* while set, all keys are swallowed (stock muted) */
static const char*keyfile="/tmp/irserv_key"; /* last pressed keycode, read by dfb2i */
static int dry_run=0;
static char ldpath[1024]="/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS";
static char json_path[256]="/Customer/irserv_keys.json";

struct binding{int code;char cmd[512];pid_t pid;};
static struct binding binds[MAX_BIND];
static int nbinds=0;

static void logmsg(const char*fmt,...){
    va_list ap;va_start(ap,fmt);
    char buf[512];vsnprintf(buf,sizeof buf,fmt,ap);va_end(ap);
    fprintf(stderr,"[irserv] %s\n",buf);fflush(stderr);
    ulogc(UL_BG_CYAN,"irserv","%s",buf);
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

static void recompute_active(void){
    mire_active=0;
    for(int i=0;i<nbinds;i++)if(binds[i].pid>0){mire_active=1;break;}
}

/* parse flat JSON {"code":"cmd",...}: quoted strings come in key/value
   pairs; a pair binds when the key is all digits. Tolerant of whitespace,
   nested-looking junk and trailing commas - anything unparseable is
   skipped, never fatal. */
static int load_bindings(void){
    int oc[MAX_BIND],op[MAX_BIND],on=nbinds;
    for(int i=0;i<on;i++){oc[i]=binds[i].code;op[i]=binds[i].pid;}

    nbinds=0;
    static char buf[16384];
    static char store[MAX_BIND*2][520];
    int fd=open(json_path,O_RDONLY);
    if(fd<0){
        /* built-in default: Netflix -> interactive mire */
        binds[0].code=104;
        snprintf(binds[0].cmd,sizeof binds[0].cmd,"/Customer/dfb2i --time 0 --dlid 1");
        binds[0].pid=-1;nbinds=1;
        logmsg("no %s - default Netflix->dfb2i",json_path);
        recompute_active();
        return nbinds;
    }
    int n=read(fd,buf,sizeof buf-1);close(fd);
    if(n<=0){logmsg("empty %s",json_path);recompute_active();return 0;}
    buf[n]=0;

    int nv=0;char*p=buf;
    while(*p&&nv<MAX_BIND*2){
        while(*p&&*p!='"')p++;if(!*p)break;p++;
        int si=0;char*o=store[nv];
        while(*p&&*p!='"'&&si<519){if(*p=='\\'&&p[1])p++;o[si++]=*p++;}
        o[si]=0;
        while(*p&&*p!='"')p++;if(*p)p++;
        if(si>0)nv++;
    }
    for(int i=0;i+1<nv&&nbinds<MAX_BIND;i+=2){
        char*k=store[i],*v=store[i+1];
        if(!isdigit((unsigned char)k[0]))continue;
        int code=atoi(k);if(code<=0||!*v)continue;
        binds[nbinds].code=code;
        snprintf(binds[nbinds].cmd,sizeof binds[nbinds].cmd,"%s",v);
        binds[nbinds].pid=-1;nbinds++;
    }
    /* inherit pids for codes still bound; kill children of removed codes */
    for(int i=0;i<nbinds;i++)
        for(int j=0;j<on;j++)
            if(binds[i].code==oc[j]){binds[i].pid=op[j];break;}
    for(int j=0;j<on;j++){
        int found=0;
        for(int i=0;i<nbinds;i++)if(binds[i].code==oc[j])found=1;
        if(!found&&op[j]>0){kill(op[j],SIGTERM);logmsg("key %d unbound - killed pid %d",oc[j],op[j]);}
    }
    logmsg("loaded %d key bindings from %s",nbinds,json_path);
    recompute_active();
    return nbinds;
}

static int find_binding(int code){
    for(int i=0;i<nbinds;i++)if(binds[i].code==code)return i;
    return -1;
}

#ifdef PSO_SESSION
static pid_t session_pid=-1;
static int remote_fd=-1;
static int shortcut=104;
static int session_enabled;

/* Never touch the input devices or wait for a graphics child here. */
static void refresh_session(void){
    static struct stat last;
    struct stat st;
    if(lstat(PSO_CONFIG,&st)){
        session_enabled=0;
        last.st_ino=0;
        return;
    }
    if(last.st_ino==st.st_ino && last.st_mtim.tv_sec==st.st_mtim.tv_sec &&
       last.st_mtim.tv_nsec==st.st_mtim.tv_nsec)return;
    last=st;
    Session cfg;
    if(!read_config(&cfg,PSO_CONFIG)){
        session_enabled=-1;
        return;
    }
    shortcut=cfg.shortcut;
    session_enabled=cfg.enabled;
    json_decref(cfg.root);
}

static void start_session(void){
    Session cfg;
    if(!read_config(&cfg,PSO_CONFIG))return;
    int pair[2];
    if(cfg.enabled && cfg.shortcut==shortcut && trusted_binary(cfg.binary) &&
       socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)==0){
        session_pid=fork();
        if(session_pid==0){
            close(pair[0]);
            close(irfd);close(uifd);
            if(ul_fd>=0)close(ul_fd);
            char fd[24];snprintf(fd,sizeof fd,"%d",pair[1]);
            if(fcntl(pair[1],F_SETFD,0))_exit(126);
            char *args[]={(char *)cfg.binary,PSO_CONFIG,fd,NULL};
            char *env[]={NULL};
            execve(cfg.binary,args,env);
            _exit(127);
        }
        close(pair[1]);
        if(session_pid>0)remote_fd=pair[0];
        else close(pair[0]);
    }
    json_decref(cfg.root);
}

static int route_session(const struct input_event *ev){
    if(session_pid>0){
        if(ev->type==EV_KEY && remote_fd>=0){
            char msg[40];
            int n=snprintf(msg,sizeof msg,"%u %d",ev->code,ev->value);
            if(send(remote_fd,msg,n,MSG_DONTWAIT|MSG_NOSIGNAL)!=n){
                close(remote_fd);remote_fd=-1;
            }
        }
        return 1;
    }
    if(ev->type!=EV_KEY || dry_run)return 0;
    if(ev->value==1)refresh_session();
    if(session_enabled && ev->code==shortcut){
        if(ev->value==1 && session_enabled>0 && !mire_active)start_session();
        return 1;
    }
    int slot=find_binding(ev->code);
    return mire_active && slot>=0 && binds[slot].pid<=0;
}
#endif

/* toggle the program bound to keycode: SIGTERM if running, else spawn.
   Child gets LD_LIBRARY_PATH and its own /tmp/irserv_<code>.log. */
static void toggle_binding(int slot){
    struct binding*b=&binds[slot];
    if(dry_run){logmsg("key %d (dry-run)",b->code);return;}
    if(b->pid>0){
        if(kill(b->pid,SIGTERM)==0){
            int st;waitpid(b->pid,&st,0);
            logmsg("key %d prog stopped (pid %d)",b->code,b->pid);
        }else logmsg("kill key %d: %s",b->code,strerror(errno));
        b->pid=-1;recompute_active();
        return;
    }
    char buf[512];snprintf(buf,sizeof buf,"%s",b->cmd);
    char*argv[32];int na=0;
    char*tok=strtok(buf," \t");
    while(tok&&na<31){argv[na++]=tok;tok=strtok(NULL," \t");}
    argv[na]=NULL;if(na==0)return;
    pid_t p=fork();
    if(p<0){logmsg("fork: %s",strerror(errno));return;}
    if(p==0){
        char lg[64];snprintf(lg,sizeof lg,"/tmp/irserv_%d.log",b->code);
        int dn=open(lg,O_WRONLY|O_CREAT|O_TRUNC,0644);
        if(dn>=0){dup2(dn,1);dup2(dn,2);}
        setenv("LD_LIBRARY_PATH",ldpath,1);
        execvp(argv[0],argv);
        _exit(127);
    }
    b->pid=p;mire_active=1;
    logmsg("key %d -> '%s' (pid %d)",b->code,b->cmd,p);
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
            printf("usage: %s [device] [--json PATH] [--dry-run] [--ldpath PATH]\n",argv[0]);
            return 0;
        }else if(!strcmp(a,"-j")||!strcmp(a,"--json"))snprintf(json_path,sizeof json_path,"%s",argv[++i]);
        else if(!strcmp(a,"-n")||!strcmp(a,"--dry-run"))dry_run=1;
        else if(!strcmp(a,"-l")||!strcmp(a,"--ldpath"))snprintf(ldpath,sizeof ldpath,"%s",argv[++i]);
        else{fprintf(stderr,"unknown arg: %s\n",a);return 1;}
    }
    signal(SIGINT,onsig);signal(SIGTERM,onsig);signal(SIGPIPE,SIG_IGN);
    ulog_init();
    ulogc(UL_BG_CYAN,"irserv","starting dev=%s",dev);

    /* retry opening the IR node: driver may probe slightly after we start */
    for(int t=0;t<30;t++){
        irfd=open(dev,O_RDONLY|O_NONBLOCK);
        if(irfd>=0)break;
        usleep(100000);
    }
    if(irfd<0){perror("open ir device");return 1;}
    /* singleton check: grab briefly - a second irserv fails here and exits.
       Released immediately: normal operation is UNGRABBED (tvos reads
       event0 natively); grab is only taken while overlays run. */
    if(ioctl(irfd,EVIOCGRAB,1)<0){
        logmsg("EVIOCGRAB: %s",strerror(errno));
        close(irfd);return 1;
    }
    ioctl(irfd,EVIOCGRAB,0);
    int grabbed=0;

    load_bindings();
    logmsg("sniffing; %d bound keys -> local progs, stock native",nbinds);

    struct input_event ev;
    memset(&ev,0,sizeof ev);
    int nev=0;
    while(!stop){
#ifdef PSO_SESSION
        if(session_pid>0 && waitpid(session_pid,NULL,WNOHANG)==session_pid){
            if(remote_fd>=0)close(remote_fd);
            remote_fd=-1;session_pid=-1;
        }
#endif
        ssize_t r=read(irfd,&ev,sizeof ev);
        if(r<0){
            if(errno==EAGAIN||errno==EWOULDBLOCK){usleep(2000);continue;}
            if(errno==EINTR)continue;
            logmsg("read: %s",strerror(errno));break;
        }
        if(r!=sizeof ev)continue;
        /* reap exited children, refresh mire_active */
        for(int i=0;i<nbinds;i++){
            if(binds[i].pid>0){
                int st;
                if(waitpid(binds[i].pid,&st,WNOHANG)==binds[i].pid){
                    logmsg("key %d prog exited (status %d)",binds[i].code,st);
                    binds[i].pid=-1;
                }
            }
        }
        recompute_active();
#ifdef PSO_SESSION
        int want_grab=mire_active||session_pid>0;
#else
        int want_grab=mire_active;
#endif
        if(want_grab!=grabbed){
            if(ioctl(irfd,EVIOCGRAB,want_grab?1:0)==0){
                grabbed=want_grab;
                logmsg("%s",grabbed?"grabbed (stock muted)":"ungrabbed (stock live)");
            }
        }
        /* remember last pressed key for the interactive mire (value 1=press,
           2=autorepeat; releases value 0 are ignored) */
        if(ev.type==EV_KEY && ev.value>=1)
            record_key((int)ev.code);
#ifdef PSO_SESSION
        if(route_session(&ev))continue;
#endif
        if(ev.type==EV_KEY){
            int bi=find_binding((int)ev.code);
            if(bi>=0){
                if(ev.value==1){
                    load_bindings();           /* hot-reload: JSON edits apply now */
                    bi=find_binding((int)ev.code);
                    if(bi>=0)toggle_binding(bi);
                }
                continue;
            }
        }
        nev++;
    }
#ifdef PSO_SESSION
    if(remote_fd>=0)close(remote_fd);
#endif
    for(int i=0;i<nbinds;i++)if(binds[i].pid>0)kill(binds[i].pid,SIGTERM);
    if(uifd>=0){ioctl(uifd,UI_DEV_DESTROY);close(uifd);}
    close(irfd); /* releases EVIOCGRAB */
    logmsg("bye (%d events proxied)",nev);
    return 0;
}
