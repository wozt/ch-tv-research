#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
static void mycb(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3){
    printf("CALLBACK a0=%08x a1=%08x a2=%08x a3=%08x\n",a0,a1,a2,a3);
    /* guess: a0=buf a1=len */
    if(a0>0x10000 && a1>0 && a1<8192){
        unsigned char*b=(unsigned char*)(uintptr_t)a0;
        FILE*f=fopen("/tmp/hdcpkey.bin","wb"); fwrite(b,1,a1,f); fclose(f);
        printf("  dumped %u bytes -> /tmp/hdcpkey.bin\n",a1);
        for(int i=0;i<32&&i<a1;i++)printf("%02x",b[i]);printf("...\n");
    }
}
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libhdcpCA.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen fail %s\n",dlerror());return 1;}
    void**cb=(void**)dlsym(h,"g_pfnHDCP22_GetHdcpKey");
    printf("cb slot=%p old=%p\n",cb,cb?*cb:0);
    if(cb)*cb=(void*)mycb;
    int(*Open)(void)=dlsym(h,"HCS_OpenSession");
    int(*SRD)(int,const char*)=dlsym(h,"HCS_SecureReadDeviceKey");
    printf("OpenSession=%d\n",Open());
    int rr=SRD(1,"/certificate/hdcp2_key.bin");
    printf("SRD(rx)=%d\n",rr);
    return 0;
}
