/* memfind3 <start> <end> <outprefix> — scan /dev/mem for VALID uImage headers.
 * uImage header (all big-endian):
 *   0x00 magic 0x27051956
 *   0x04 hcrc  = crc32(header[8..63])
 *   0x08 time, 0x0C size, 0x10 load, 0x14 ep, 0x18 dcrc
 *   0x1C os,arch,type,comp (1B each), 0x20 name[32]
 * Validates: magic, hcrc, size sane (<64MB), os in 0..20, arch in 0..20,
 * type in 0..10, comp in 0..5, name printable. On hit dumps 16MB. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

static uint32_t crc_table[256];
static void crc_init(void){
    for(uint32_t i=0;i<256;i++){
        uint32_t c=i;
        for(int k=0;k<8;k++) c=(c&1)?0xEDB88320u^(c>>1):(c>>1);
        crc_table[i]=c;
    }
}
static uint32_t crc32_(const unsigned char*p,size_t n){
    uint32_t c=0xFFFFFFFFu;
    for(size_t i=0;i<n;i++) c=crc_table[(c^p[i])&0xFF]^(c>>8);
    return c^0xFFFFFFFFu;
}
static uint32_t be32(const unsigned char*p){return (p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];}

static int valid_uimage(const unsigned char*h){
    if(be32(h)!=0x27051956u) return 0;
    uint32_t hcrc=be32(h+4);
    if(crc32_(h+8,56)!=hcrc) return 0;
    uint32_t sz=be32(h+12);
    if(sz==0||sz>0x4000000) return 0;
    unsigned char os=h[28],arch=h[29],typ=h[30],comp=h[31];
    if(os>20||arch>20||typ>10||comp>5) return 0;
    int printable=0;
    for(int i=0;i<32;i++){unsigned char c=h[32+i];if(c==0)break;if(c>=32&&c<127)printable++;else return 0;}
    if(printable<3) return 0;
    return 1;
}

int main(int argc,char**argv){
    unsigned long s=strtoul(argv[1],0,0),e=strtoul(argv[2],0,0);
    const char*pref=argv[3];
    crc_init();
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("mem");return 1;}
    size_t CH=4*1024*1024+4096;
    unsigned char*b=malloc(CH);
    if(!b)return 1;
    int found=0;
    for(unsigned long a=s;a<e;a+=4*1024*1024){
        size_t want=CH;if(a+want>e)want=e-a;
        ssize_t r=pread(fd,b,want,a);
        if(r<=0)continue;
        for(ssize_t i=0;i+64<=r;i++){
            if(b[i]==0x27&&b[i+1]==0x05&&b[i+2]==0x19&&b[i+3]==0x56&&valid_uimage(b+i)){
                unsigned long hit=a+i;
                char on[300];snprintf(on,sizeof on,"%s_%lx.bin",pref,hit);
                int ofd=open(on,O_WRONLY|O_CREAT|O_TRUNC,0644);
                fprintf(stderr,"UIMAGE @0x%lx size=0x%x name=%.32s -> %s\n",
                    hit,be32(b+i+12),b+i+32,on);
                unsigned long base=hit>0x400000?hit-0x400000:0;
                unsigned char db[65536];
                for(unsigned long p=base;p<base+0x1400000&&p<e;p+=sizeof db){
                    ssize_t rr=pread(fd,db,sizeof db,p);
                    if(rr<=0)break;
                    if(write(ofd,db,rr)<=0)break;
                }
                close(ofd);found++;
            }
        }
        if((a-s)%(64*1024*1024)==0)fprintf(stderr,"..0x%lx\n",a);
    }
    fprintf(stderr,"done found=%d\n",found);
    return 0;
}
