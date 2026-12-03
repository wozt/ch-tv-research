// pnlinit - try to initialise kernel PNL via Utopia MStar API on CHiQ U43H7L.
// Goal: make MDrv_PNL_Init run so PNL ioctls (GetMirrorStatus etc.) stop
// mutex-timing-out and oopsing. Read-only-ish: init only, no modeset.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <stdlib.h>

typedef int (*V0_t)(void);
typedef int (*V1_t)(void*);
typedef int (*V2_t)(void*,int);
typedef void*(*UO_t)(int,void*,void*,void*);

static void *h2, *hPNL, *hXC, *hGOP;
static UO_t UtopiaOpen_p;

static void *sym(void*h,const char*n){ void*p=dlsym(h,n); if(!p)p=dlsym(RTLD_DEFAULT,n); if(!p) fprintf(stderr,"  MISSING %s\n",n); return p; }

int main(int argc,char**argv){
    setvbuf(stdout,NULL,_IONBF,0);
    int variant = argc>1?atoi(argv[1]):0;
    const char*deps[] = {
        "/lib/libpthread.so.0",
        "/lib/librt.so.1",
        "/mslib/libcrypto.so.0.9.8",
        "/mslib/libssl.so.0.9.8",
        "/mslib/libdirect-1.4.so.0",
        "/mslib/libfusion-1.4.so.0",
        "/mslib/libdirectfb-1.4.so.0",
        "/mslib/libMStarSDK.so",
        "/mslib/libMStarSDK_customer.so",
        "/mslib/utopia/libMsOS.so",
        "/mslib/utopia/libdrvMMIO.so",
        "/mslib/utopia/libdrvIPAUTH.so",
        "/mslib/utopia/libapiPNL.so",
        "/mslib/utopia/libapiXC.so",
        "/mslib/utopia/libapiGOP.so",
    };
    for(int i=0;i<15;i++){
        void*h=dlopen(deps[i],RTLD_NOW|RTLD_GLOBAL);
        const char*e=dlerror();
        fprintf(stderr,"dlopen %s = %p err=%s\n",deps[i],h,e?e:"-");
        if(!h) continue;
        if(i==9) h2=h;
        else if(strstr(deps[i],"PNL")) hPNL=h;
        else if(strstr(deps[i],"XC")) hXC=h;
        else if(strstr(deps[i],"GOP")) hGOP=h;
    }
    if(!h2){ fprintf(stderr,"no MsOS\n"); return 1; }

    void (*mos_init)(void) = (void(*)(void))sym(h2,"MsOS_Init");
    void (*shm_init)(void) = (void(*)(void))sym(h2,"MsOS_SHM_Init");
    void (*uinit)(void) = (void(*)(void))sym(h2,"UtopiaInit");
    if(mos_init) mos_init();
    if(shm_init) shm_init();
    if(uinit) uinit();
    void (*gopreg)(void) = (void(*)(void))sym(h2,"GOPRegisterToUtopia");
    void (*pnlreg)(void) = hPNL?(void(*)(void))sym(hPNL,"PNLRegisterToUtopia"):NULL;
    if(gopreg){ gopreg(); fprintf(stderr,"GOPRegisterToUtopia done\n"); }
    if(pnlreg){ pnlreg(); fprintf(stderr,"PNLRegisterToUtopia done\n"); }
    fprintf(stderr,"utopia stack init done\n");

    UtopiaOpen_p = (UO_t)sym(h2,"UtopiaOpen");
    static void *pnl_inst;
    if(UtopiaOpen_p){
        void*r=UtopiaOpen_p(12,&pnl_inst,0,0);
        fprintf(stderr,"UtopiaOpen PNL ret=%p inst=%p\n",r,pnl_inst);
    }

    /* variant selects which init call to try */
    if(hPNL){
        if(variant==0){
            V1_t f=(V1_t)sym(hPNL,"MApi_PNL_Init");
            if(f){ int r=f(0); printf("MApi_PNL_Init(0) = %d\n",r); }
        } else if(variant==1){
            V2_t f=(V2_t)sym(hPNL,"MApi_PNL_Init_U2");
            if(f&&pnl_inst){ int r=f(pnl_inst,0); printf("MApi_PNL_Init_U2(inst,0) = %d\n",r); }
        } else if(variant==2){
            V2_t f=(V2_t)sym(hPNL,"MApi_PNL_Init_U2");
            if(f&&pnl_inst){ int r=f(pnl_inst,1); printf("MApi_PNL_Init_U2(inst,1) = %d\n",r); }
        } else if(variant==3){
            /* sanity query that used to be safe */
            V0_t f=(V0_t)sym(hPNL,"MApi_PNL_GetDefVFreq");
            if(f) printf("PNL DefVFreq = %d\n", f());
        }
    }
    fprintf(stderr,"probe done\n");
    return 0;
}
