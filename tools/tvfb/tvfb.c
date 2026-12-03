// tvfb - direct framebuffer poke tool for CHiQ U43H7L (MStar m7322)
// XC_MAIN_FB pool: 88MB @ 0x38F82000, carved into ~4MB surfaces.
// Usage:
//   tvfb info
//   tvfb rect [SURF] X Y W H RRGGBB   filled rect in surface SURF (default 0)
//   tvfb fill [SURF] RRGGBB           fill surface
//   tvfb scan                            report which surfaces changed (live decode)
//   tvfb shot [SURF] OUT.raw W H      dump raw RGB565 of a surface
// Pixel format assumed RGB565 tight-packed 1920x1080.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

#define FB_PHYS  0x38F82000UL
#define FB_LEN   0x5800000UL
#define SURF_SZ  0x400000UL
#define FB_W     1920
#define FB_H     1080

static uint8_t *pool;
static uint16_t *surf(int s){ return (uint16_t*)(pool + (size_t)s*SURF_SZ); }

static uint16_t rgb2rgb565(unsigned rgb){
    unsigned r=(rgb>>16)&0xff,g=(rgb>>8)&0xff,b=rgb&0xff;
    return (uint16_t)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
}
static int map_pool(void){
    int fd=open("/dev/mem",O_RDWR|O_SYNC);
    if(fd<0){perror("open /dev/mem");return -1;}
    pool=mmap(NULL,FB_LEN,PROT_READ|PROT_WRITE,MAP_SHARED,fd,FB_PHYS);
    if(pool==MAP_FAILED){perror("mmap");return -1;}
    return 0;
}
static void put(int s,int x,int y,uint16_t c){
    if(x<0||y<0||x>=FB_W||y>=FB_H)return;
    surf(s)[(size_t)y*FB_W+x]=c;
}

int main(int argc,char**argv){
    if(argc<2){fprintf(stderr,"usage: tvfb info|rect|fill|scan|shot ...\n");return 1;}
    if(!strcmp(argv[1],"info")){
        printf("pool phys=0x%lx len=0x%lx, %d surfaces of 4MB, %dx%d RGB565\n",
               FB_PHYS,FB_LEN,(int)(FB_LEN/SURF_SZ),FB_W,FB_H);
        return 0;
    }
    if(map_pool())return 1;
    if(!strcmp(argv[1],"rect")){
        /* tvfb rect [SURF] X Y W H RRGGBB  — SURF optional if 7 args total */
        int s=0,x,y,w,h; unsigned rgb;
        if(argc==8){s=atoi(argv[2]);x=atoi(argv[3]);y=atoi(argv[4]);w=atoi(argv[5]);h=atoi(argv[6]);rgb=strtoul(argv[7],0,16);}
        else if(argc==7){x=atoi(argv[2]);y=atoi(argv[3]);w=atoi(argv[4]);h=atoi(argv[5]);rgb=strtoul(argv[6],0,16);}
        else {fprintf(stderr,"bad args\n");return 1;}
        uint16_t c=rgb2rgb565(rgb);
        for(int yy=y;yy<y+h;yy++)for(int xx=x;xx<x+w;xx++)put(s,xx,yy,c);
        printf("rect surf%d %d,%d %dx%d #%06x\n",s,x,y,w,h,rgb);
        return 0;
    }
    if(!strcmp(argv[1],"fill")){
        int s=argc>2?atoi(argv[2]):-1;
        unsigned rgb=strtoul(argv[argc-1],0,16);
        uint16_t c=rgb2rgb565(rgb);
        int lo=s<0?0:s, hi=s<0?(int)(FB_LEN/SURF_SZ):s+1;
        for(int i=lo;i<hi;i++)for(size_t j=0;j<SURF_SZ/2;j++)((uint16_t*)surf(i))[j]=c;
        printf("filled surf%d-%d #%06x\n",lo,hi-1,rgb);
        return 0;
    }
    if(!strcmp(argv[1],"shot")){
        int s=0; char*out; int w,h;
        if(argc==6){s=atoi(argv[2]);out=argv[3];w=atoi(argv[4]);h=atoi(argv[5]);}
        else if(argc==5){out=argv[2];w=atoi(argv[3]);h=atoi(argv[4]);}
        else {fprintf(stderr,"bad args\n");return 1;}
        FILE*f=fopen(out,"wb");if(!f){perror("fopen");return 1;}
        uint16_t*sf=surf(s);
        for(int y=0;y<h&&y<FB_H;y++)fwrite(&sf[(size_t)y*FB_W],2,w<FB_W?w:FB_W,f);
        fclose(f);printf("wrote %s (surf%d)\n",out,s);return 0;
    }
    fprintf(stderr,"bad args\n");return 1;
}
