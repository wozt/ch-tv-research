// osdcprobe - query/adjust OSDC output timing via Utopia ioctls on CHiQ U43H7L
// Usage: osdcprobe [mode vfreq]   mode=InitSetting arg0 (2/3/4), vfreq=x10 (300/600)
//        osdcprobe            -> read-only probe
// Sequence mirrors mapi_video::SetOSDCOutputTiming: 0x11a init -> 0x11b vfreq -> 0x11c commit
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>

typedef void*(*UO_t)(int,void*,void*,void*);
typedef int (*UI_t)(void*,int,void*);

static void *sym(const char*n){ void*p=dlsym(RTLD_DEFAULT,n); if(!p) fprintf(stderr,"  MISSING %s\n",n); return p; }

int main(int argc,char**argv){
    setvbuf(stdout,NULL,_IONBF,0);
    int mode = argc>1 ? atoi(argv[1]) : -1;
    int vfreq = argc>2 ? atoi(argv[2]) : 0;
    const char*deps[] = {
        "/lib/libpthread.so.0",
        "/lib/librt.so.1",
        "/mslib/libcrypto.so.0.9.8",
        "/mslib/libssl.so.0.9.8",
        "/mslib/libdirect-1.4.so.0",
        "/mslib/libfusion-1.4.so.0",
        "/mslib/libdirectfb-1.4.so.0",
        "/mslib/utopia/libMsOS.so",
        "/mslib/utopia/libdrvMMIO.so",
        "/mslib/utopia/libdrvIPAUTH.so",
        "/mslib/utopia/libapiPNL.so",
        "/mslib/utopia/libapiXC.so",
        "/mslib/utopia/libapiGOP.so",
    };
    for(unsigned i=0;i<sizeof(deps)/sizeof(deps[0]);i++){
        void*h=dlopen(deps[i],RTLD_NOW|RTLD_GLOBAL);
        if(!h) fprintf(stderr,"dlopen %s FAIL: %s\n",deps[i],dlerror());
    }
    void (*mos_init)(void) = (void(*)(void))sym("MsOS_Init");
    void (*shm_init)(void) = (void(*)(void))sym("MsOS_SHM_Init");
    void (*uinit)(void) = (void(*)(void))sym("UtopiaInit");
    void (*gopreg)(void) = (void(*)(void))sym("GOPRegisterToUtopia");
    if(mos_init) mos_init();
    if(shm_init) shm_init();
    if(uinit) uinit();
    if(gopreg) gopreg();
    fprintf(stderr,"utopia ready\n");

    UO_t UtopiaOpen_p = (UO_t)sym("UtopiaOpen");
    UI_t UtopiaIoctl_p = (UI_t)sym("UtopiaIoctl");
    static void *xc_inst;
    if(UtopiaOpen_p) UtopiaOpen_p(8,&xc_inst,0,0);
    fprintf(stderr,"xc inst=%p\n",xc_inst);
    if(!xc_inst || !UtopiaIoctl_p){ fprintf(stderr,"no xc instance\n"); return 1; }

    if(mode < 0){
        uint16_t f=0xBEEF;
        int r=UtopiaIoctl_p(xc_inst,0x11b,&f);
        printf("probe 0x11b ret=%d val=0x%x\n",r,f);
        /* MApi_XC_PCMonitor_Get_VFreqx1KNoDelay -> ioctl 0x1be
           struct {pad@0, a0@4, out@8, a1@12}; returns out on success */
        for(int a0=0;a0<4;a0++)for(int a1=0;a1<4;a1++){
            uint32_t b[4]={0,(uint32_t)a0,0,(uint32_t)a1};
            int rr=UtopiaIoctl_p(xc_inst,0x1be,b);
            printf("0x1be a0=%d a1=%d ret=%d out=0x%x\n",a0,a1,rr,b[2]);
        }
        return 0;
    }

    /* MS_XC_OSDC_CTRL_INFO from cusdata Customer_1.ini [OSDC]:
       {OC_ClK_En=1, Bypass=0, InvAlpha=1, HsyncVfde=0, HfdeVfde=1, pad, u16 Lpll=45} */
    unsigned char info[8] = {1,0,1,0,1,0,45,0};
    uint32_t initarg[4] = { (uint32_t)mode, 0, (uint32_t)(uintptr_t)info, 0 };
    int r=UtopiaIoctl_p(xc_inst,0x11a,initarg);
    printf("ioctl 0x11a InitSetting mode=%d ret=%d\n",mode,r);
    if(vfreq>0){
        uint16_t f=(uint16_t)vfreq;
        r=UtopiaIoctl_p(xc_inst,0x11b,&f);
        printf("ioctl 0x11b vfreq=%d ret=%d\n",vfreq,r);
    }
    int z[2]={0,0};
    r=UtopiaIoctl_p(xc_inst,0x11c,z);
    printf("ioctl 0x11c commit ret=%d\n",r);
    fprintf(stderr,"done\n");
    return 0;
}
