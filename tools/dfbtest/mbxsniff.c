#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <stdint.h>
#include <time.h>
int main(int argc,char**argv){
    setvbuf(stdout,0,_IONBF,0);
    int secs=argc>1?({int v=0;char*p=argv[1];while(*p>="0"&&*p<="9")v=v*10+*p++-48;v;}):30;
    int fd=open("/dev/msmailbox",O_RDWR);
    if(fd<0){perror("open");return 1;}
    uint32_t init[4]={2,0,1500,0};
    printf("init=%d\n",ioctl(fd,0xC0106D00,init));
    /* register a spread of classes like DoSMbxInit + a few others */
    for(int id=0x30;id<=0x40;id++){
        struct{uint32_t id; uint16_t t; uint16_t o1; uint16_t o2;} r={id,8,0,0};
        int x=ioctl(fd,0xC00A6D02,&r);
        if(x)printf("reg 0x%02x=%d\n",id,x);
    }
    uint8_t en=1; printf("enable=%d\n",ioctl(fd,0xC0056D09,&en));
    time_t t0=time(0);
    int n=0;
    while(time(0)-t0<secs){
        struct{uint32_t id; uint32_t buf; uint32_t to; uint32_t a; uint32_t b;} rv;
        uint8_t buf[64]; memset(buf,0,sizeof buf);
        rv.id=0; rv.buf=(uint32_t)buf; rv.to=2000; rv.a=0; rv.b=0;
        int r=ioctl(fd,0xC0146D07,&rv);
        if(r==0){
            printf("[%lds] id=0x%02x len? msg:",time(0)-t0,rv.id);
            for(int i=0;i<24;i++)printf(" %02x",buf[i]);
            printf("\n");
            n++;
        }
    }
    printf("total=%d\n",n);
    return 0;
}
