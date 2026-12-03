// tvfbsurf2 - full byte-compare scan of XC_MAIN_FB pool in 4MB surfaces.
// Reports per-surface changed byte counts between two samples.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

#define FB_PHYS 0x38F82000UL
#define FB_LEN  0x5800000UL
#define SURF    0x400000UL    /* 4 MB = 1920*1080*2 + slack */

int main(int argc,char**argv){
    int delay=argc>1?atoi(argv[1]):3;
    int nsurf=FB_LEN/SURF;
    int fd=open("/dev/mem",O_RDWR|O_SYNC);
    if(fd<0){perror("open");return 1;}
    uint8_t*p=mmap(NULL,FB_LEN,PROT_READ,MAP_SHARED,fd,FB_PHYS);
    if(p==MAP_FAILED){perror("mmap");return 1;}

    uint8_t*snap=malloc(SURF);
    printf("%3s  %-12s  %10s  %10s\n","#","phys","changed","nz_bytes");
    /* first pass: store per-surface changed counts needs two snaps of each.
       Do pass1 into malloc'd array of surfaces? 88MB too big? RAM has 300MB, ok. */
    uint8_t*all=malloc(FB_LEN);
    if(!all){fprintf(stderr,"malloc fail\n");return 1;}
    memcpy(all,p,FB_LEN);
    sleep(delay);
    for(int s=0;s<nsurf;s++){
        uint8_t*q=p+(size_t)s*SURF,*o=all+(size_t)s*SURF;
        long ch=0,nz=0;
        for(size_t i=0;i<SURF;i++){
            if(q[i]!=o[i])ch++;
            if(q[i])nz++;
        }
        if(ch||nz)
            printf("%3d  0x%08lx  %10ld  %10ld\n",s,FB_PHYS+(unsigned long)s*SURF,ch,nz);
    }
    return 0;
}
