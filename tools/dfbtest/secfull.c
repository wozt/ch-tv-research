#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
static void dump(const char*n,uint8_t*b,int l){printf("%s:",n);for(int i=0;i<l;i++)printf(" %02x",b[i]);printf("\n");}
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen fail %s\n",dlerror());return 1;}
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");
    printf("Oem_Secure_Init=%d\n",oinit?oinit():-1);
    int(*f0)(void);
    int(*f1)(void*);
    int(*f2)(void*,int);
    int(*f3)(void*,void*,int);
    uint8_t b[512];
#define TRY2(name,sig,...) do{void*fp=dlsym(h,name);if(!fp){printf("%s: no sym\n",name);break;} \
    int(*fn)()=fp; int r=fn(__VA_ARGS__); printf("%s -> %d\n",name,r);}while(0)
    f0=dlsym(h,"OEM_IsKeyboxValid"); printf("IsKeyboxValid -> %d\n",f0?f0():-99);
    memset(b,0,sizeof b);
    f2=dlsym(h,"OEM_GetKeyData"); if(f2){int r=f2(b,256);printf("GetKeyData -> %d\n",r);dump("keydata",b,128);}
    memset(b,0,sizeof b);
    f2=dlsym(h,"GetKey"); if(f2){int r=f2(b,64);printf("GetKey -> %d\n",r);dump("getkey",b,64);}
    memset(b,0,sizeof b);
    f2=dlsym(h,"OEM_GetDeviceID"); if(f2){int r=f2(b,32);printf("OEM_GetDeviceID(32) -> %d\n",r);dump("devid32",b,32);}
    memset(b,0,sizeof b);
    f2=dlsym(h,"GetDeviceID"); if(f2){int r=f2(b,32);printf("GetDeviceID(32) -> %d\n",r);dump("devid",b,32);}
    memset(b,0,sizeof b);
    f2=dlsym(h,"GetRandom"); if(f2){int r=f2(b,32);printf("GetRandom -> %d\n",r);dump("rnd",b,32);}
    memset(b,0,sizeof b);
    f2=dlsym(h,"GetRTC"); if(f2){int r=f2(b,16);printf("GetRTC -> %d\n",r);dump("rtc",b,16);}
    /* SHA256("abc") known answer */
    {uint8_t in[4]={'a','b','c',0}; uint8_t out[32]; memset(out,0,32);
     int(*fs)(void*,int,void*)=dlsym(h,"DoSHA256");
     if(fs){int r=fs(in,3,out);printf("DoSHA256 -> %d\n",r);dump("sha256abc",out,32);}}
    /* unit tests */
    f0=dlsym(h,"vuduDRM_unitTest"); if(f0){printf(">>> vuduDRM_unitTest <<<\n");printf("vuduDRM_unitTest -> %d\n",f0());}
    f0=dlsym(h,"vuduDRM_Secure_Init"); if(f0)printf("vuduDRM_Secure_Init -> %d\n",f0());
    /* secure file length guesses */
    const char*names[]={"keybox","keybox.bin","oemkey","drmkey","secure","vudu","oem","/mnt/keybox","key.pem","/applications/MWB/certificates/key.pem",0};
    f1=dlsym(h,"DDI_Get_SecureFileLength");
    for(int i=0;names[i]&&f1;i++){int r=f1((void*)names[i]);printf("SecFileLen(%s) -> %d\n",names[i],r);}
    return 0;
}
