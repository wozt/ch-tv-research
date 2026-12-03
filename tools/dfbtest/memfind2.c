/* memfind2 <start> <end> <outprefix> — scan /dev/mem for uImage magic
 * (0x27051956 BE) or zImage magic; on hit dump 16MB to <outprefix>_ADDR.bin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc,char**argv){
    unsigned long s=strtoul(argv[1],0,0),e=strtoul(argv[2],0,0);
    const char*pref=argv[3];
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("mem");return 1;}
    size_t CH=4*1024*1024+4096;
    unsigned char*b=malloc(CH);
    if(!b)return 1;
    unsigned char um[4]={0x27,0x05,0x19,0x56}; /* uImage magic as stored? check both */
    unsigned char um2[4]={0x56,0x19,0x05,0x27};
    unsigned char zm[4]={0x18,0x28,0x6f,0x01};
    unsigned char zm2[4]={0x01,0x6f,0x28,0x18};
    int found=0;
    for(unsigned long a=s;a<e&&!found;a+=4*1024*1024){
        size_t want=CH;if(a+want>e)want=e-a;
        ssize_t r=pread(fd,b,want,a);
        if(r<=0)continue;
        for(ssize_t i=0;i+4<=r;i++){
            int isum=!memcmp(b+i,um,4)||!memcmp(b+i,um2,4);
            int iszm=!memcmp(b+i,zm,4)||!memcmp(b+i,zm2,4);
            if(isum||iszm){
                unsigned long hit=a+i;
                char on[300];snprintf(on,sizeof on,"%s_%lx.bin",pref,hit);
                int ofd=open(on,O_WRONLY|O_CREAT|O_TRUNC,0644);
                fprintf(stderr,"HIT %s @0x%lx -> %s\n",isum?"UIMAGE":"ZMAGIC",hit,on);
                unsigned long base=hit>0x800000?hit-0x800000:0;
                unsigned char db[65536];
                for(unsigned long p=base;p<base+0x1000000&&p<e;p+=sizeof db){
                    ssize_t rr=pread(fd,db,sizeof db,p);
                    if(rr<=0)break;
                    if(write(ofd,db,rr)<=0)break;
                }
                close(ofd);found++;
                if(found>=8)break;
            }
        }
    }
    fprintf(stderr,"done found=%d\n",found);
    return 0;
}
