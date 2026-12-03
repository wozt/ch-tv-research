#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libhdcpCA.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen fail %s\n",dlerror());return 1;}
    int(*Open)(void)=dlsym(h,"HCS_OpenSession");
    int(*IsOp)(void)=dlsym(h,"HCS_IsOptee");
    printf("IsOptee=%d\n",IsOp?IsOp():-1);
    int r=Open(); printf("OpenSession=%d\n",r);
    /* try SecureReadDeviceKey(flag,path) and (flag,path,out) */
    int(*SRD)(int,const char*)=dlsym(h,"HCS_SecureReadDeviceKey");
    static unsigned char buf[4096]; memset(buf,0,sizeof buf);
    int rr=SRD(1,"/certificate/hdcp2_key.bin");
    printf("SRD(rx)=%d\n",rr);
    rr=SRD(0,"/certificate/hdcp2_tx_key.bin");
    printf("SRD(tx)=%d\n",rr);
    return 0;
}
