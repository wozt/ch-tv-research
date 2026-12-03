// evgrab - raw evdev sniffer/grabber for CHiQ U43H7L IR remote.
// Runs ON the TV (ARM, static). Opens an input event node, optionally
// EVIOCGRABs it (exclusive: stock UI stops receiving keys), and prints
// every input_event as: type code value (hex) + timestamp ms.
//
// Usage: evgrab [device] [options]
//   device            default /dev/input/event0
//   -g, --grab        EVIOCGRAB the device (default ON)
//   -s, --snoop       do NOT grab (observe only, stock keeps working)
//   -n, --count N     exit after N events
//   -t, --time SEC    exit after SEC seconds (0 = forever)
//   -h, --help        this help
//
// Restore stock: just exit (or Ctrl-C) — the grab is released on close.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <linux/input.h>

static volatile sig_atomic_t stop=0;
static void onsig(int s){(void)s;stop=1;}

static const char* tname(unsigned t){
    switch(t){
    case EV_SYN:return "SYN";case EV_KEY:return "KEY";case EV_REL:return "REL";
    case EV_ABS:return "ABS";case EV_MSC:return "MSC";case EV_SW:return "SW";
    case EV_LED:return "LED";case EV_SND:return "SND";case EV_REP:return "REP";
    case EV_FF:return "FF";case EV_PWR:return "PWR";case EV_FF_STATUS:return "FFST";
    default:return "???";
    }
}

int main(int argc,char**argv){
    const char*dev="/dev/input/event0";
    int grab=1,count=-1,tsec=0;
    int i=1;
    for(;i<argc;i++){
        const char*a=argv[i];
        if(a[0]!='-'){dev=a;continue;} /* device path anywhere */
        if(!strcmp(a,"-h")||!strcmp(a,"--help")){
            printf("usage: %s [device] [-g|--grab] [-s|--snoop] [-n N|--count N] [-t SEC|--time SEC]\n",argv[0]);
            return 0;
        }else if(!strcmp(a,"-g")||!strcmp(a,"--grab"))grab=1;
        else if(!strcmp(a,"-s")||!strcmp(a,"--snoop"))grab=0;
        else if((!strcmp(a,"-n")||!strcmp(a,"--count"))&&i+1<argc)count=atoi(argv[++i]);
        else if((!strcmp(a,"-t")||!strcmp(a,"--time"))&&i+1<argc)tsec=atoi(argv[++i]);
        else{fprintf(stderr,"unknown arg: %s\n",a);return 1;}
    }
    signal(SIGINT,onsig);signal(SIGTERM,onsig);signal(SIGPIPE,SIG_IGN);

    int fd=open(dev,O_RDONLY|O_NONBLOCK);
    if(fd<0){perror("open");return 1;}
    if(grab){
        if(ioctl(fd,EVIOCGRAB,1)<0)perror("EVIOCGRAB");
        else fprintf(stderr,"[evgrab] grabbed %s — stock UI gets NO keys until exit\n",dev);
    }else fprintf(stderr,"[evgrab] snoop mode (no grab)\n");

    struct input_event ev;
    struct timeval t0;gettimeofday(&t0,NULL);
    long seen=0;
    for(;;){
        if(stop)break;
        if(tsec>0){
            struct timeval tn;gettimeofday(&tn,NULL);
            if(tn.tv_sec-t0.tv_sec>=tsec)break;
        }
        ssize_t n=read(fd,&ev,sizeof ev);
        if(n==sizeof ev){
            struct timeval tn;gettimeofday(&tn,NULL);
            long ms=(tn.tv_sec-t0.tv_sec)*1000+(tn.tv_usec-t0.tv_usec)/1000;
            printf("%8ldms type=%-4s(%u) code=0x%04x(%u) value=%d\n",
                   ms,tname(ev.type),ev.type,ev.code,ev.code,ev.value);
            fflush(stdout);
            seen++;
            if(count>0&&seen>=count)break;
        }else{
            if(n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK){perror("read");break;}
            usleep(20000);
        }
    }
    if(grab)ioctl(fd,EVIOCGRAB,0); /* explicit ungrab before close */
    close(fd);
    fprintf(stderr,"[evgrab] released %s (%ld events)\n",dev,seen);
    return 0;
}
