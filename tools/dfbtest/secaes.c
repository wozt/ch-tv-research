#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
/* ST_AES_ParamStruct guess (~80B) mirroring _FireAesdma stack layout */
struct aesparam{
    uint32_t f0;        /* @0  */
    uint8_t *buf;       /* @4  */
    uint32_t len;       /* @8  */
    uint32_t mode;      /* @12 */
    uint8_t  k1[16];    /* @16 */
    uint32_t f32;       /* @32 */
    uint8_t  k2[16];    /* @36 */
    uint8_t  pad[12];   /* @52..63 */
    uint32_t f64;       /* @64? */
    uint8_t  tail[16];  /* @68? template @60..75 */
};
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("fail\n");return 1;}
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");oinit();
    int(*aes)(void*)=dlsym(h,"DoAES128Decryption");
    int(*aese)(void*)=dlsym(h,"DoAES128Encryption");
    printf("aes=%p aese=%p\n",aes,aese);
    /* FIPS-197: key 000102..0f, ct 69c4e0d8..., pt 00112233... */
    uint8_t key[16]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    uint8_t ct[16]={0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    uint8_t pt[16]={0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    struct aesparam p; memset(&p,0,sizeof p);
    p.f0=0; p.buf=ct; p.len=16; p.mode=0;
    memcpy(p.k1,key,16);       /* guess: key @16 */
    p.f32=2;
    if(aes){printf(">>> DoAES128Decryption <<<\n");int r=aes(&p);printf("ret=%d\n",r);
        for(int i=0;i<16;i++)printf("%02x ",ct[i]);printf("\n");}
    memset(&p,0,sizeof p);
    p.f0=0; p.buf=pt; p.len=16; p.mode=0;
    memcpy(p.k1,key,16); p.f32=2;
    if(aese){printf(">>> DoAES128Encryption <<<\n");int r=aese(&p);printf("ret=%d\n",r);
        for(int i=0;i<16;i++)printf("%02x ",pt[i]);printf("\n");}
    return 0;
}
