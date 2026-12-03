// msrvprobe - query per-plane output timings via MSrv_Video on CHiQ U43H7L
// Read-only getters only.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>

typedef void*(*G0_t)(void);
typedef int  (*M0_t)(void*);

int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    /* dep order: control provides GetMSrvVideo, common provides MSrv_Video */
    const char*libs[]={
        "/mslib/libcrypto.so.0.9.8",
        "/mslib/libssl.so.0.9.8",
        "/mslib/libsqlite3.so.0",
        "/mslib/libmdroid.so",
        "/mslib/libtvoscommon.so",
        "/mslib/libsysteminfo.so",
        "/mslib/libAPM.so",
        "/mslib/libSystemService.so",
        "/mslib/libmsrv_control.so",
        "/mslib/libmsrv_common.so",
        NULL};
    void*hC=NULL,*hV=NULL;
    for(int i=0;libs[i];i++){
        void*h=dlopen(libs[i],RTLD_NOW|RTLD_GLOBAL);
        const char*e=dlerror();
        fprintf(stderr,"dlopen %s = %p err=%s\n",libs[i],h,e?e:"-");
        if(!h) continue;
        if(strstr(libs[i],"control")) hC=h;
        if(strstr(libs[i],"common")) hV=h;
    }
    if(!hC||!hV){ fprintf(stderr,"missing libs\n"); return 1; }

    G0_t getVideo=(G0_t)dlsym(hC,"_ZN19MSrv_Control_common12GetMSrvVideoEv");
    if(!getVideo){ fprintf(stderr,"no GetMSrvVideo\n"); return 1; }
    void*vid=getVideo();
    fprintf(stderr,"MSrv_Video = %p\n",vid);
    if(!vid){ fprintf(stderr,"null video svc\n"); return 1; }

    struct { const char*n; void*f; } fns[]={
        {"GetSocOutputTiming",  dlsym(hV,"_ZN10MSrv_Video18GetSocOutputTimingEv")},
        {"GetXcOutputTiming",   dlsym(hV,"_ZN10MSrv_Video17GetXcOutputTimingEv")},
        {"GetOcOutputTiming",   dlsym(hV,"_ZN10MSrv_Video17GetOcOutputTimingEv")},
        {"GetOSDOutputTiming",  dlsym(hV,"_ZN10MSrv_Video18GetOSDOutputTimingEv")},
        {"GetOsdInputTiming",   dlsym(hV,"_ZN10MSrv_Video17GetOsdInputTimingEv")},
        {"GetResolution",       dlsym(hV,"_ZN10MSrv_Video13GetResolutionEv")},
        {NULL,NULL}};
    for(int i=0;fns[i].n;i++){
        if(!fns[i].f){ fprintf(stderr,"  missing %s\n",fns[i].n); continue; }
        M0_t f=(M0_t)fns[i].f;
        int v=f(vid);
        printf("%-20s = %d (0x%x)\n",fns[i].n,v,v);
    }
    fprintf(stderr,"msrvprobe done\n");
    return 0;
}
