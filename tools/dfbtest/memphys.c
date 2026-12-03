/* Scan physical DRAM via /dev/mem for decrypted kernel image markers.
 * Usage: memphys <start_hex> <end_hex>
 * Patterns: uImage 0x27051956, zImage 0x016f2818@+0x24 ("ARMd" hdr),
 * "Linux version", "MStar", KLSign/MTKL.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

static int has(const unsigned char*b,size_t n,const void*p,size_t m){
    if(m>n)return 0;for(size_t i=0;i+m<=n;i++)if(!memcmp(b+i,p,m))return 1;return 0;
}
int main(int argc,char**argv){
    unsigned long s=strtoul(argv[1],0,0),e=strtoul(argv[2],0,0);
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("/dev/mem");return 1;}
    size_t CH=4*1024*1024+4096;
    unsigned char*b=malloc(CH);
    const unsigned char pats[][8]={
        {0x56,0x19,0x05,0x27},          /* uImage magic LE? stored BE -> bytes 27 05 19 56 */
    };
    /* uImage magic is big-endian 27051956 -> bytes 27 05 19 56 */
    unsigned char um[4]={0x27,0x05,0x19,0x56};
    unsigned char zm[4]={0x18,0x28,0x6f,0x01}; /* 016f2818 LE */
    const char*lv="Linux version";
    unsigned long hits=0;
    for(unsigned long a=s;a<e;a+=4*1024*1024){
        size_t want=CH; if(a+want>e)want=e-a;
        ssize_t r=pread(fd,b,want,a);
        if(r<=0){printf("read fail @0x%lx\n",a);continue;}
        for(ssize_t i=0;i+4<=r;i++){
            if(!memcmp(b+i,um,4)){printf("UIMAGE  @0x%lx\n",a+i);hits++;}
            else if(!memcmp(b+i,zm,4)){printf("ZMAGIC  @0x%lx\n",a+i);hits++;}
        }
        if(has(b,r,lv,13)){printf("LINUXVER region @0x%lx\n",a);hits++;}
        if((a-s)%(64*1024*1024)==0)fprintf(stderr,"..0x%lx\n",a);
    }
    printf("done, %lu hits\n",hits);
    return 0;
}
