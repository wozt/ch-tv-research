// tvsnap - dump the CHiQ TV framebuffer to a PPM file.
// Reads /dev/mem at the XC_MAIN_FB pool (mmap.ini: ADR 0x38F82000).
//
// Usage:
//   tvsnap out.ppm [width] [height] [bpp] [offset_hex]
//     width  default 1920, height 1080
//     bpp    bytes per pixel: 2 (RGB565) or 4 (BGRA/XRGB)
//     offset default 0x38F82000 (physical)
//   tvsnap -r out.raw ...   raw dump, no PPM header
//
// The GOP surface may be tiled - if the image looks wrong, the pool
// layout needs adjusting (stride/surface offset).
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

static uint16_t rd16(const unsigned char*p){return (uint16_t)(p[0]|(p[1]<<8));}

int main(int argc,char**argv){
    const char*out="/tmp/screen.ppm";
    int W=1920,H=1080,bpp=2,raw=0,i=1;
    unsigned long base=0x38F82000UL;
    if(argc>1&&!strcmp(argv[1],"-r")){raw=1;i=2;}
    if(argc>i)out=argv[i++];
    if(argc>i)W=atoi(argv[i++]);
    if(argc>i)H=atoi(argv[i++]);
    if(argc>i)bpp=atoi(argv[i++]);
    if(argc>i)base=strtoul(argv[i++],NULL,0);
    size_t sz=(size_t)W*H*bpp;

    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("/dev/mem");return 1;}
    size_t maplen=(((base&0xfff)+sz+0xfff)&~0xfffUL);
    unsigned char*m=mmap(NULL,maplen,PROT_READ,MAP_SHARED,fd,base&~0xfffUL);
    if(m==MAP_FAILED){perror("mmap");return 1;}
    unsigned char*px=m+(base&0xfff);

    FILE*f=fopen(out,"wb");
    if(!f){perror(out);return 1;}
    if(raw){fwrite(px,1,sz,f);fclose(f);printf("wrote %zu bytes raw -> %s\n",sz,out);return 0;}
    fprintf(f,"P6\n%d %d\n255\n",W,H);
    unsigned char*row=malloc((size_t)W*3);
    if(!row){fclose(f);return 1;}
    for(int y=0;y<H;y++){
        unsigned char*dst=row;
        unsigned char*src=px+(size_t)y*W*bpp;
        for(int x=0;x<W;x++,src+=bpp){
            if(bpp==2){
                uint16_t v=rd16(src);
                *dst++=(unsigned char)(((v>>11)&31)*255/31);
                *dst++=(unsigned char)(((v>>5)&63)*255/63);
                *dst++=(unsigned char)((v&31)*255/31);
            } else {
                *dst++=src[2]; *dst++=src[1]; *dst++=src[0]; // BGRA->RGB
            }
        }
        fwrite(row,1,(size_t)W*3,f);
    }
    fclose(f); free(row);
    printf("wrote %s (%dx%d bpp%d @0x%lx)\n",out,W,H,bpp,base);
    return 0;
}
