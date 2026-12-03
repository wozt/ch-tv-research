// pmprobe - connect to the live PictureManager service on CHiQ U43H7L
// Modes:
//   pmprobe            -> query only (read-only)
//   pmprobe lock HEX   -> lockOutputTiming(EN_TIMING), stays alive (lock held
//                         while process lives; binder death may auto-release)
//   pmprobe unlock     -> unlockOutputTiming()
//   pmprobe set HEX    -> lockOutputTiming then immediately unlock (one-shot)
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dlfcn.h>

typedef int   (*MethI_t)(void*);
typedef int   (*MethI2_t)(void*,int);
typedef int   (*MethI3_t)(void*,int,int);
typedef int   (*MethI2p_t)(void*,void*);
typedef void  (*Conn_t)(void*);

static void *sym(void*h,const char*n){ void*p=dlsym(h,n); if(!p)fprintf(stderr,"  MISSING %s\n",n); return p; }

int main(int argc, char **argv){
    setvbuf(stdout,NULL,_IONBF,0);
    const char *mode = argc>1?argv[1]:"query";
    int timing = argc>2?strtol(argv[2],NULL,0):-1;

    void *hDr = dlopen("/mslib/libmdroid.so", RTLD_NOW|RTLD_GLOBAL);
    void *hT = dlopen("/mslib/libtvoscommon.so", RTLD_NOW|RTLD_GLOBAL);
    void *hPM = dlopen("/mslib/libpicturemanager.so", RTLD_NOW|RTLD_GLOBAL);
    const char*pe=dlerror();
    fprintf(stderr,"libpicturemanager = %p err=%s\n",hPM,pe?pe:"-");
    if(!hPM) return 1;

    Conn_t conn = (Conn_t)sym(hPM,"_ZN14PictureManager7connectEv");
    MethI_t cnt = (MethI_t)sym(hPM,"_ZN14PictureManager27GetSupportedTimingListCountEv");
    MethI2p_t lst = (MethI2p_t)sym(hPM,"_ZN14PictureManager22GetSupportedTimingListEP14St_Timing_Infos");
    MethI_t cur = (MethI_t)sym(hPM,"_ZN14PictureManager18getCurrentTimingIdEv");
    MethI2_t lck = (MethI2_t)sym(hPM,"_ZN14PictureManager16lockOutputTimingEi");
    MethI_t unl = (MethI_t)sym(hPM,"_ZN14PictureManager18unlockOutputTimingEv");
    MethI3_t fr = (MethI3_t)sym(hPM,"_ZN14PictureManager12forceFreerunEbb");
    MethI3_t osdres = (MethI3_t)sym(hPM,"_ZN14PictureManager16setOsdResolutionEii");
    MethI_t rep = (MethI_t)sym(hPM,"_ZN14PictureManager16getReproduceRateEv");
    MethI2_t setrep = (MethI2_t)sym(hPM,"_ZN14PictureManager16setReproduceRateEi");
    MethI2_t k4k = (MethI2_t)sym(hPM,"_ZN14PictureManager20keepScalerOutput4k2kEb");
    if(!conn||!lck||!unl){ fprintf(stderr,"missing symbols\n"); return 1; }

    static void *pm_slot = 0;
    conn(&pm_slot);
    fprintf(stderr,"connect done, pm=%p\n",pm_slot);
    if(!pm_slot){ fprintf(stderr,"connect failed\n"); return 1; }

    if(cnt) printf("SupportedTimingListCount = %d\n",cnt(pm_slot));
    if(cur) printf("CurrentTimingId = %d\n",cur(pm_slot));
    if(lst&&cnt){
        int n=cnt(pm_slot);
        unsigned char buf[16*32]; memset(buf,0,sizeof buf);
        lst(pm_slot,buf);
        for(int i=0;i<n&&i<16;i++){
            unsigned short*w=(unsigned short*)(buf+i*10);
            printf("  timing[%d]: %ux%u @%u flag=%u id=%u\n",i,
                w[0],w[1],w[2],buf[i*10+6],*(unsigned short*)(buf+i*10+8));
        }
    }

    if(!strcmp(mode,"query")) return 0;

    if(!strcmp(mode,"unlock")){
        int r=unl(pm_slot); printf("unlockOutputTiming ret=%d\n",r); return 0;
    }
    if(!strcmp(mode,"fr")){
        /* pmprobe fr b1 b2 -> forceFreerun(b1,b2); negative arg = toggle off */
        int b1=argc>2?atoi(argv[2]):-1, b2=argc>3?atoi(argv[3]):-1;
        if(!fr){fprintf(stderr,"no forceFreerun\n");return 1;}
        int r=fr(pm_slot,b1,b2);
        printf("forceFreerun(%d,%d) ret=%d\n",b1,b2,r);
        return 0;
    }
    if(!strcmp(mode,"osdres")){
        int a=argc>2?atoi(argv[2]):0, b=argc>3?atoi(argv[3]):0;
        if(!osdres){fprintf(stderr,"no setOsdResolution\n");return 1;}
        int r=osdres(pm_slot,a,b);
        printf("setOsdResolution(%d,%d) ret=%d\n",a,b,r);
        return 0;
    }
    if(!strcmp(mode,"k4k")){
        if(!k4k){fprintf(stderr,"no keepScalerOutput4k2k\n");return 1;}
        int b=argc>2?atoi(argv[2]):0;
        int r=k4k(pm_slot,b);
        printf("keepScalerOutput4k2k(%d) ret=%d\n",b,r);
        return 0;
    }
    if(!strcmp(mode,"rep")){
        if(rep) printf("getReproduceRate = %d\n",rep(pm_slot));
        if(setrep&&timing>=0){int r=setrep(pm_slot,timing);printf("setReproduceRate(%d) ret=%d\n",timing,r);}
        return 0;
    }
    if(!strcmp(mode,"lock")||!strcmp(mode,"set")){
        int r=lck(pm_slot,timing);
        printf("lockOutputTiming(0x%x) ret=%d\n",timing,r);
        if(!strcmp(mode,"set")){ int u=unl(pm_slot); printf("unlock ret=%d\n",u); return 0; }
        /* stay alive so the lock/client stays registered */
        for(;;) pause();
    }
    fprintf(stderr,"unknown mode %s\n",mode);
    return 1;
}
