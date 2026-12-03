#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
static void dump(const char*n,uint8_t*b,int l){printf("%s:",n);for(int i=0;i<l;i++)printf(" %02x",b[i]);printf("\n");}
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("fail\n");return 1;}
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");oinit();
    uint8_t in[64]={0},out[256]; memset(out,0,sizeof out);
    memcpy(in,"abc",3);
    int(*fsha)(void*,int,void*)=dlsym(h,"DoSHA256");
    if(fsha){int r=fsha(in,3,out);printf("SHA256(abc)=%d\n",r);dump("sha",out,32);}
    memset(out,0,sizeof out);
    int(*fhmac)(void*,int,void*,int,void*)=dlsym(h,"DoHMAC256");
    if(fhmac){int r=fhmac(in,3,out,32,in);printf("HMAC=%d\n",r);dump("hmac",out,32);}
    memset(out,0,sizeof out);
    int(*frsa)(void*,int,void*,int,void*)=dlsym(h,"DoRSA256");
    if(frsa){int r=frsa(in,3,out,256,in);printf("RSA=%d\n",r);dump("rsa",out,64);}
    memset(out,0,sizeof out);
    int(*frtc)(void*)=dlsym(h,"GetRTC");
    if(frtc){int r=frtc(out);printf("RTC=%d\n",r);dump("rtc",out,16);}
    memset(out,0,sizeof out);
    int(*fclk)(unsigned char)=dlsym(h,"SetAesdmaClk");
    if(fclk)printf("SetAesdmaClk=%d\n",fclk(1));
    return 0;
}
