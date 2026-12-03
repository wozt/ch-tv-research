// tvgop - probe /dev/gop: mmap register windows and dump them.
// Usage: tvgop [offset_hex] [len_hex] [dumpfile]
//   tvgop            -> try mmap offset 0 len 0x10000, print nonzero regs
//   tvgop OFF LEN OUT-> dump LEN bytes at mmap offset OFF to OUT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

int main(int argc,char**argv){
    off_t off=argc>1?strtoul(argv[1],0,0):0;
    size_t len=argc>2?strtoul(argv[2],0,0):0x10000;
    const char*out=argc>3?argv[3]:NULL;
    int fd=open("/dev/gop",O_RDWR|O_SYNC);
    if(fd<0){perror("open /dev/gop");return 1;}
    volatile uint32_t*m=mmap(NULL,len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,off);
    if(m==MAP_FAILED){perror("mmap");return 1;}
    printf("mapped /dev/gop off=0x%lx len=0x%zx\n",(long)off,len);
    if(out){
        FILE*f=fopen(out,"wb");fwrite((void*)m,4,len/4,f);fclose(f);
        printf("wrote %s\n",out);return 0;
    }
    /* print nonzero 32-bit regs */
    int n=0;
    for(size_t i=0;i<len/4 && n<200;i++){
        uint32_t v=m[i];
        if(v){printf("  +0x%04zx: 0x%08x\n",i*4,v);n++;}
    }
    printf("(%d nonzero regs shown)\n",n);
    return 0;
}
