// tvfbsurf - scan XC_MAIN_FB pool for the live scanout surface.
// Splits the 88MB pool into blocks and reports which blocks contain
// pixels that CHANGE between two samples (live UI scanout).
// Usage: tvfbsurf [delay_sec] [block_kb]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

#define FB_PHYS 0x38F82000UL
#define FB_LEN  0x5800000UL
#define STEP    512            /* sample stride inside block */

int main(int argc,char**argv){
    int delay=argc>1?atoi(argv[1]):2;
    int blkb=argc>2?atoi(argv[2]):2048;         /* 2 MB blocks */
    int blkbytes=blkb*1024;
    int nblk=FB_LEN/blkbytes;
    int nsamp=blkbytes/STEP;
    int fd=open("/dev/mem",O_RDWR|O_SYNC);
    if(fd<0){perror("open");return 1;}
    uint8_t*p=mmap(NULL,FB_LEN,PROT_READ,MAP_SHARED,fd,FB_PHYS);
    if(p==MAP_FAILED){perror("mmap");return 1;}

    uint8_t*s1=malloc((size_t)nblk*nsamp),*s2=malloc((size_t)nblk*nsamp);
    for(int pass=0;pass<2;pass++){
        uint8_t*dst=pass?s2:s1;
        for(int b=0;b<nblk;b++){
            uint8_t*q=p+(size_t)b*blkbytes;
            for(int i=0;i<nsamp;i++) dst[b*nsamp+i]=q[(size_t)i*STEP];
        }
        if(!pass)sleep(delay);
    }
    printf("%8s  %-10s  %s\n","block_KB","phys","changed_samples");
    for(int b=0;b<nblk;b++){
        int d=0,nz=0;
        for(int i=0;i<nsamp;i++){
            uint8_t v=s2[b*nsamp+i];
            if(v)nz=1;
            if(v!=s1[b*nsamp+i])d++;
        }
        if(d||nz)
            printf("%8d  0x%08lx  %s%d%s\n",blkb,FB_PHYS+(unsigned long)b*blkbytes,
                   d?"CHANGED ":"",d,d?"":"(static,nonzero)");
    }
    return 0;
}
