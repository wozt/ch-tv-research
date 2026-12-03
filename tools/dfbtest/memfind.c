/* memfind <start> <end> <out> — scan /dev/mem; on uImage+zImage pair,
 * immediately dump 16MB to <out> and exit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc,char**argv){
    unsigned long s=strtoul(argv[1],0,0),e=strtoul(argv[2],0,0);
    const char*out=argv[3];
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("mem");return 1;}
    size_t CH=4*1024*1024+4096;
    unsigned char*b=malloc(CH);
    if(!b){fprintf(stderr,"nomem\n");return 1;}
    unsigned char um[4]={0x27,0x05,0x19,0x56};
    unsigned char zm[4]={0x18,0x28,0x6f,0x01};
    int ofd=open(out,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(ofd<0){perror("out");return 1;}
    for(unsigned long a=s;a<e;a+=4*1024*1024){
        size_t want=CH;if(a+want>e)want=e-a;
        ssize_t r=pread(fd,b,want,a);
        if(r<=0)continue;
        for(ssize_t i=0;i+8<=r;i++){
            if(!memcmp(b+i,um,4)&&!memcmp(b+i+4,zm,4)){
                unsigned long hit=a+i;
                fprintf(stderr,"HIT @0x%lx dumping 16MB\n",hit);
                /* dump hit-4KB .. +16MB-4KB aligned down */
                unsigned long base=hit&~0xfffUL;
                unsigned char db[65536];
                for(unsigned long p=base;p<base+0x1000000;p+=sizeof db){
                    ssize_t rr=pread(fd,db,sizeof db,p);
                    if(rr<=0)break;
                    write(ofd,db,rr);
                }
                close(ofd);
                printf("dumped from 0x%lx\n",base);
                return 0;
            }
        }
        if((a-s)%(64*1024*1024)==0)fprintf(stderr,"..0x%lx\n",a);
    }
    fprintf(stderr,"no hit\n");
    return 1;
}
