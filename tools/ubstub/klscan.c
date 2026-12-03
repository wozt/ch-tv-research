/* klscan - bare-metal U-Boot stub.
 * Loaded at 0x23200000, results table at 0x23300000.
 * Scans DRAM 0x20000000-0x25600000 for image signatures:
 *   'UIMG'  uImage magic 0x27051956 (bytes 27 05 19 56)
 *   'ZIMG'  zImage magic 0x016f2818 (bytes 18 28 6f 01) at any offset
 *   'MTKL'  ascii "MTKL"
 *   'LINUX' ascii "Linux version"
 *   'GZIP'  gzip magic 1f 8b 08
 * Table layout at 0x23300000:
 *   +0x00 magic 0x4B4C4644 ('KLFD')
 *   +0x04 count
 *   +0x08 entries[64]: {u32 addr, u32 tag, u32 val0, u32 val1}
 *   +0x108 snapshot of 0x22000000 first 64 bytes (16 words)
 *   +0x148 snapshot of 0x23000000 first 64 bytes
 * Then returns to U-Boot (mov pc,lr). */
#define RESULT_BASE ((volatile unsigned int*)0x23300000)
#define SCAN_START 0x20000000u
#define SCAN_END   0x60000000u

static unsigned int rd32(unsigned int a){return *(volatile unsigned int*)a;}

void _start(void){
    volatile unsigned int *tab=RESULT_BASE;
    tab[0]=0x4B4C4644u;
    tab[1]=0;
    unsigned int cnt=0;
    for(unsigned int a=SCAN_START;a<SCAN_END-8;a+=4){
        unsigned int w=rd32(a);
        unsigned int tag=0;
        if(w==0x27051956u) tag='UIMG';
        else if(w==0x016f2818u) tag='ZIMG';
        else {
            unsigned char*c=(unsigned char*)a;
            if(c[0]=='M'&&c[1]=='T'&&c[2]=='K'&&c[3]=='L') tag='MTKL';
            else if(c[0]=='L'&&c[1]=='i'&&c[2]=='n'&&c[3]=='u'&&c[4]=='x') tag='LINX';
            else if(c[0]==0x1f&&c[1]==0x8b&&c[2]==0x08) tag='GZIP';
        }
        if(tag && cnt<60){
            unsigned int*b=tab+2+cnt*4;
            b[0]=a;b[1]=tag;b[2]=rd32(a+4);b[3]=rd32(a+8);
            cnt++;
        }
    }
    tab[1]=cnt;
    /* snapshots */
    volatile unsigned int *s1=tab+0x42; /* +0x108 */
    volatile unsigned int *s2=tab+0x52; /* +0x148 */
    for(int i=0;i<16;i++) s1[i]=rd32(0x22000000+i*4);
    for(int i=0;i<16;i++) s2[i]=rd32(0x23000000+i*4);
    tab[0]=0x4B4C4644u; /* done marker stays */
    /* return: let compiler emit normal epilogue (restores saved lr -> pc) */
}
