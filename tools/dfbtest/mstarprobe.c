// mstarprobe - query per-output timings via mapi_timing_transform_container
// Read-only: GetInstance + GetOutput for each EN_MAPI_OUTPUT_TYPE.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>

typedef void*(*G0_t)(void);
typedef int  (*GetOut_t)(void*,int,uint32_t*);
typedef int  (*GetList_t)(void*,uint32_t*,uint16_t);

int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    const char*libs[]={
        "/mslib/libcrypto.so.0.9.8",
        "/mslib/libssl.so.0.9.8",
        "/mslib/libsqlite3.so.0",
        "/mslib/libmdroid.so",
        "/mslib/libtvoscommon.so",
        "/mslib/libSystemService.so",
        "/mslib/libjpeg.so.62",
        "/mslib/libpng.so.3",
        "/mslib/libcurl.so.4",
        "/mslib/libxml2.so.2",
        "/mslib/libfreetype.so.6",
        "/mslib/libdirectfb-1.4.so.0",
        "/mslib/libdirect-1.4.so.0",
        "/mslib/libfusion-1.4.so.0",
        "/mslib/libMStarSDK.so",
        "/mslib/libMStarSDK_customer.so",
        NULL};
    void*hSDK=NULL;
    for(int i=0;libs[i];i++){
        void*h=dlopen(libs[i],RTLD_NOW|RTLD_GLOBAL);
        const char*e=dlerror();
        fprintf(stderr,"dlopen %s = %p err=%s\n",libs[i],h,e?e:"-");
        if(!h) continue;
        if(strstr(libs[i],"MStarSDK.so")) hSDK=h;
    }
    if(!hSDK){ fprintf(stderr,"no SDK\n"); return 1; }

    G0_t getInst=(G0_t)dlsym(hSDK,"_ZN31mapi_timing_transform_container11GetInstanceEv");
    if(!getInst){ fprintf(stderr,"no GetInstance\n"); return 1; }
    void*inst=getInst();
    fprintf(stderr,"timing_transform_container = %p\n",inst);
    if(!inst){ fprintf(stderr,"null instance\n"); return 1; }

    GetOut_t getOut=(GetOut_t)dlsym(hSDK,"_ZN31mapi_timing_transform_container9GetOutputE19EN_MAPI_OUTPUT_TYPER14EN_MAPI_TIMING");
    GetList_t getList=(GetList_t)dlsym(hSDK,"_ZN31mapi_timing_transform_container22GetSupportedTimingListEP14EN_MAPI_TIMINGt");
    if(getOut){
        for(int t=0;t<10;t++){
            uint32_t tm=0xdeadbeef;
            int r=getOut(inst,t,&tm);
            printf("GetOutput(type=%d) ret=%d timing=0x%x (%u)\n",t,r,tm,tm);
        }
    }
    if(getList){
        uint32_t list[64]; memset(list,0,sizeof(list));
        int r=getList(inst,list,64);
        printf("GetSupportedTimingList ret=%d :",r);
        for(int i=0;i<r&&i<32;i++) printf(" 0x%x",list[i]);
        printf("\n");
    }
    fprintf(stderr,"mstarprobe done\n");
    return 0;
}
