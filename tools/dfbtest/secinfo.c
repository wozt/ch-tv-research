#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <stdint.h>
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    int fd=open("/dev/msmailbox",O_RDWR);
    printf("fd=%d\n",fd); if(fd<0)return 1;
    /* init like CreateSystem: port=2, type=0, timeout=1500 */
    uint32_t init[4]={2,0,1500,0};
    int r=ioctl(fd,0xC0106D00,init);
    printf("init=%d\n",r);
    for(int t=0;t<5;t++){
        uint8_t buf[16]; memset(buf,0,sizeof buf);
        struct{uint32_t a; uint32_t p; uint8_t l; uint8_t pad[3];} arg;
        arg.a=t; arg.p=(uint32_t)buf; arg.l=8; memset(arg.pad,0,3);
        /* buf is userspace VA - kernel copies to it directly */
        r=ioctl(fd,0xC00D6D0B,&arg);
        printf("info[%d] ret=%d buf:",t,r);
        for(int i=0;i<8;i++)printf(" %02x",buf[i]);
        printf("\n");
    }
    return 0;
}
