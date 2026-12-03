#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
typedef void*(*GI)(void);
typedef int(*Disp)(void*,int,const void*,uint32_t,void*,uint32_t,uint32_t*);
typedef int(*OpenS)(void);
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*t=dlopen("/mslib/libteec.so",RTLD_NOW|RTLD_GLOBAL);(void)t;
    void*h=dlopen("/applications/Netflix/lib/libNetflixWebCryptoCARef.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen %s\n",dlerror());return 1;}
    GI gi=(GI)dlsym(h,"_ZN17MstarWebCryptoDpi11getInstanceEv");
    OpenS ots=(OpenS)dlsym(h,"_ZN17MstarWebCryptoDpi14openTeeSessionEi");
    Disp dsp=(Disp)dlsym(h,"_ZN17MstarWebCryptoDpi13nfTeeDispatchEiPKhjPhjPj");
    int(*COpen)(void)=dlsym(h,"MStarNfxTEECaOpenSession");
    printf("gi=%p ots=%p dsp=%p COpen=%p\n",gi,ots,dsp,COpen);
    void*o=gi?gi():0; printf("instance=%p\n",o);
    if(ots&&o)printf("openTeeSession=%d\n",ots());
    if(COpen)printf("COpen=%d\n",COpen());
    if(!o||!dsp)return 1;
    static unsigned char in[256],out[8192]; memset(in,0,sizeof in);
    uint32_t ol;
    int cmds[]={0,1,2,3,4,5,6,7,8,9,10,30000,30001,30002,30003,0x100,0x200,-1};
    for(int i=0;cmds[i]>=0;i++){
        memset(out,0,sizeof out);ol=0;
        int r=dsp(o,cmds[i],in,0,out,sizeof out,&ol);
        printf("cmd %d -> ret=%d outlen=%u first=%02x%02x%02x%02x\n",cmds[i],r,ol,out[0],out[1],out[2],out[3]);
    }
    return 0;
}
