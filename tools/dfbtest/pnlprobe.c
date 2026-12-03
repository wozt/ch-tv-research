// pnlprobe - query panel/display timing info via Utopia MStar API on CHiQ U43H7L
// Read-only: no timing changes, just queries.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>

typedef int (*V0_t)(void);
typedef int (*V1_t)(void*);
typedef void*(*UO_t)(int,void*,void*,void*);

static void *h2, *hPNL, *hXC, *hGOP;
static UO_t UtopiaOpen_p;

static void *sym(void*h,const char*n){ void*p=dlsym(h,n); if(!p)p=dlsym(RTLD_DEFAULT,n); if(!p) fprintf(stderr,"  MISSING %s\n",n); return p; }

int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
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
    if(mos_init){ mos_init(); }
    if(shm_init){ shm_init(); }
    if(uinit){ uinit(); }
    void (*gopreg)(void) = (void(*)(void))sym(h2,"GOPRegisterToUtopia");
    if(gopreg){ gopreg(); fprintf(stderr,"GOPRegisterToUtopia done\n"); }
    fprintf(stderr,"utopia stack init done\n");

    UtopiaOpen_p = (UO_t)sym(h2,"UtopiaOpen");

    /* self-contained PNL query (opens its own instance) */
    V0_t f=(V0_t)sym(hPNL,"MApi_PNL_GetDefVFreq");
    if(f) printf("PNL DefVFreq      = %d\n", f());

    /* open class instances: GOP=5, XC=8, PNL=12 */
    static void *gop_inst, *xc_inst, *pnl_inst;
    if(UtopiaOpen_p){
        void*r5=UtopiaOpen_p(5,&gop_inst,0,0);
        void*r8=UtopiaOpen_p(8,&xc_inst,0,0);
        void*r12=UtopiaOpen_p(12,&pnl_inst,0,0);
        fprintf(stderr,"UtopiaOpen ret: GOP=%p XC=%p PNL=%p stored: GOP=%p XC=%p PNL=%p\n",
                r5,r8,r12,gop_inst,xc_inst,pnl_inst);
    }

    /* XC _U2 getters with real instance (skip XC_Init for now) */
    if(xc_inst && hXC){
        V1_t g;
        g=(V1_t)sym(hXC,"MApi_XC_Get_Current_OutputVFreqX100_U2");
        if(g){ int v=g(xc_inst); printf("XC CurVFreqX100  = %d (%.2f Hz)\n",v,v/100.0); }
        g=(V1_t)sym(hXC,"MApi_XC_GetOutputVFreqX100_U2");
        if(g){ int v=g(xc_inst); printf("XC OutVFreqX100  = %d (%.2f Hz)\n",v,v/100.0); }
        /* OSDC destination info: MApi_XC_OSDC_GetDstInfo_U2(inst, &out?) */
        typedef int(*OD_t)(void*,void*);
        OD_t od=(OD_t)sym(hXC,"MApi_XC_OSDC_GetDstInfo_U2");
        if(od){ unsigned char b[64]; memset(b,0xAA,sizeof b); int r=od(xc_inst,b);
            printf("OSDC_GetDstInfo ret=%d:",r);
            for(int i=0;i<48;i++)printf(" %02x",b[i]); printf("\n"); }
        /* SC output vfreq via mvideo? try HAL_SC_GetOutputVFreqX100 */
        g=(V1_t)sym(hXC,"HAL_SC_GetOutputVFreqX100");
        if(g){ int v=g(xc_inst); printf("HAL_SC OutVFreqX100 = %d\n",v); }
    }
    /* GOP_GetPanelTiming(inst, index, out) -> u16 fields */
    if(gop_inst && hGOP){
        typedef int(*GPT_t)(void*,int,void*);
        GPT_t gpt=(GPT_t)sym(hGOP,"GOP_GetPanelTiming");
        if(gpt){
            for(int i=0;i<24;i++){
                uint16_t out[8]; memset(out,0xAA,sizeof(out));
                int r=gpt(gop_inst,i,out);
                printf("PanelTiming[%2d] ret=%d : %04x %04x %04x %04x %04x %04x\n",
                       i,r,out[0],out[1],out[2],out[3],out[4],out[5]);
            }
        }
    }
    /* PNL _U2 getters with real instance (may need PNL_Init) */
    if(pnl_inst && hPNL){
        V1_t g;
        g=(V1_t)sym(hPNL,"MApi_PNL_GetDefVFreq_U2");
        if(g){ int v=g(pnl_inst); printf("PNL DefVFreq_U2  = %d\n",v); }
        g=(V1_t)sym(hPNL,"MApi_PNL_GetOutTimingMode_U2");
        if(g){ int v=g(pnl_inst); printf("PNL OutTimingMode= %d\n",v); }
    }
    fprintf(stderr,"probe done\n");
    return 0;
}
