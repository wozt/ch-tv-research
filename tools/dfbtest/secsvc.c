#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
static int pi(const char*s){int v=0;while(*s>='0'&&*s<='9')v=v*10+*s++-48;return v;}
int main(int argc,char**argv){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    printf("dlopen=%p err=%s\n",h,dlerror());
    if(!h)return 1;
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");
    int(*ounit)(void)=dlsym(h,"OEM_UnitTest");
    int(*ogetid)(void*,int)=dlsym(h,"OEM_GetDeviceID");
    int(*getid)(void*,int)=dlsym(h,"GetDeviceID");
    int(*grnd)(void*,int)=dlsym(h,"OEM_GetRandom");
    printf("oinit=%p ounit=%p ogetid=%p getid=%p grnd=%p\n",oinit,ounit,ogetid,getid,grnd);
    if(oinit){int r=oinit();printf("Oem_Secure_Init -> %d\n",r);}
    if(ounit){printf(">>> OEM_UnitTest <<<\n");int r=ounit();printf("OEM_UnitTest -> %d\n",r);}
    uint8_t buf[256]; memset(buf,0,sizeof buf);
    if(ogetid){int r=ogetid(buf,64);printf("OEM_GetDeviceID -> %d\n",r);
        for(int i=0;i<64;i++){printf("%02x ",buf[i]);if(i%16==15)printf("\n");}}
    memset(buf,0,sizeof buf);
    if(getid){int r=getid(buf,64);printf("GetDeviceID -> %d\n",r);
        for(int i=0;i<64;i++){printf("%02x ",buf[i]);if(i%16==15)printf("\n");}}
    if(grnd){int r=grnd(buf,32);printf("OEM_GetRandom -> %d\n",r);
        for(int i=0;i<32;i++)printf("%02x ",buf[i]);printf("\n");}
    return 0;
}
