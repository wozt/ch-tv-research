#include <stdio.h>
#include <dlfcn.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
typedef int (*f3i)(int,int,void*);
typedef int (*f2i)(void*,unsigned long,unsigned short);
typedef int (*f1v)(void);
typedef int (*f1i)(int);
static void hd(const char*t,uint8_t*b,int n){printf("%s",t);for(int i=0;i<n;i++)printf("%02x",b[i]);printf("\n");}
int main(){setbuf(stdout,NULL);
    dlopen("/mslib/libcrypto.so.0.9.8",RTLD_LAZY|RTLD_GLOBAL);
    void*h=dlopen("/mslib/libMStarSDK.so",RTLD_LAZY|RTLD_GLOBAL);
    if(!h){printf("dlopen MStarSDK fail: %s\n",dlerror());return 1;}
    printf("SDK loaded\n");
    void*lx=dlopen("/mslib/utopia/liblinux.so",RTLD_LAZY|RTLD_GLOBAL);
    printf("liblinux=%p err=%s\n",lx,dlerror());
    void*mos=dlsym(lx?lx:RTLD_DEFAULT,"MsOS_Init");
    printf("MsOS_Init=%p\n",mos);
    if(mos)((void(*)(void))mos)();
    f3i init=(f3i)dlsym(lx?lx:RTLD_DEFAULT,"MDrv_MBX_Init");
    printf("init=%p\n",init);
    if(init){for(int p=1;p<=4;p++){int r=init(p,0,0);printf("MDrv_MBX_Init(%d)=%d\n",p,r);if(r==0)break;}}
    f1i ginfo=(f1i)0;
    void*gi=dlsym(lx?lx:RTLD_DEFAULT,"MDrv_MBX_GetInformation");
    printf("GetInformation=%p\n",gi);
    if(gi){uint8_t b[16];memset(b,0,sizeof b);int r=((int(*)(int,void*,int))gi)(1,b,8);printf("GetInfo r=%d: ",r);hd("",b,8);}
    void*sm=dlsym(h,"_ZN11mapi_secure16secure_processor10DoSMbxInitEv");
    printf("DoSMbxInit=%p\n",sm);
    void*dummy=calloc(1,256);
    if(sm)((void(*)(void*))sm)(dummy);
    void*gdi=dlsym(h,"_ZN11mapi_secure16secure_processor21_CmdSMbxToGetDeviceIDEmt");
    printf("GetDeviceIDCmd=%p\n",gdi);
    if(gdi){int r=((f2i)gdi)(dummy,0x3F700000,32);printf("GetDeviceID r=%d\n",r);}
    return 0;
}
