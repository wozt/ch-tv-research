#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
struct aesparam{
    uint32_t f0; uint8_t *buf; uint32_t len; uint32_t mode;
    uint8_t k1[16]; uint32_t f32; uint8_t k2[16];
    uint32_t f52; uint8_t f56[4]; uint8_t tail[20];
};
static void dump(uint8_t*b){for(int i=0;i<16;i++)printf("%02x ",b[i]);printf("\n");}
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h)return 1;
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");oinit();
    int(*aes)(void*)=dlsym(h,"DoAES128Decryption");
    uint8_t key[16]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    uint8_t tmpl[16]={0x00,0x07,0xff,0x41,0x54,0x53,0x4d,0x92,0xfc,0x55,0xaa,0x0f,0xff,0x01,0x10,0xe0};
    /* variant matrix */
    for(int v=0;v<4;v++){
        uint8_t ct[16]={0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
        struct aesparam p; memset(&p,0,sizeof p);
        p.buf=ct;
        switch(v){
        case 0: p.f0=16; p.len=16; p.mode=0; memcpy(p.k1,key,16); p.f32=2; break;
        case 1: p.f0=0;  p.len=16; p.mode=0; memcpy(p.k2,key,16); p.f32=0; break;
        case 2: p.f0=16; p.len=16; p.mode=0; memcpy(p.tail,key,16); p.f32=2; break;
        case 3: p.f0=0;  p.len=16; p.mode=1; memcpy(p.k1,key,16); p.f32=2; break;
        }
        int r=aes(&p);
        printf("v%d ret=%d out:",v,r);dump(ct);
    }
    return 0;
}
