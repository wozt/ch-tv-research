// evinject - inject one key event into an evdev node via write()
// usage: evinject <device> <keycode> [press|release|both] [scancode_hex]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <linux/input.h>

int main(int argc,char**argv){
    if(argc<3){fprintf(stderr,"usage: %s dev keycode [press|release|both] [scancode_hex]\n",argv[0]);return 1;}
    const char*mode=argc>3?argv[3]:"both";
    long msc=argc>4?strtol(argv[4],NULL,0):-1;
    int fd=open(argv[1],O_RDWR|O_NONBLOCK);
    if(fd<0){perror("open");return 1;}
    int kc=atoi(argv[2]);
    struct input_event ev;memset(&ev,0,sizeof ev);
    struct timeval tv;gettimeofday(&tv,NULL);
    ev.input_event_sec=tv.tv_sec;ev.input_event_usec=tv.tv_usec;
    if(msc>=0){ /* real remote emits MSC_SCAN (code 4) before EV_KEY */
        ev.type=EV_MSC;ev.code=MSC_SCAN;ev.value=msc;
        write(fd,&ev,sizeof ev);
        ev.type=EV_SYN;ev.code=0;ev.value=0;
        write(fd,&ev,sizeof ev);
        usleep(20000);
    }
    ev.type=EV_KEY;ev.code=kc;
    int vals[3]={1,2,0},nv=3;
    if(!strcmp(mode,"press")){vals[0]=1;nv=1;}
    else if(!strcmp(mode,"release")){vals[0]=0;nv=1;}
    for(int i=0;i<nv;i++){
        ev.value=vals[i];
        ssize_t w=write(fd,&ev,sizeof ev);
        printf("write val=%d -> %zd (%s)\n",vals[i],w,w<0?strerror(errno):"ok");
        ev.type=EV_SYN;ev.code=0;ev.value=0;
        w=write(fd,&ev,sizeof ev);
        printf("syn -> %zd (%s)\n",w,w<0?strerror(errno):"ok");
        ev.type=EV_KEY;
        usleep(50000);
    }
    close(fd);
    return 0;
}
