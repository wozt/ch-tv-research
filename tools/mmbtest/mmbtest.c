// Minimal MediaBrowser client — dlopen libmsrv_mmbrowser_ipc.so, construct
// MSrv_MediaBrowser, Init with replicated ST_MEDIA_BROWSER_INIT, then try
// to play a media file. Iterative RE probe (runs on stock TV).
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

static void die(const char*m){fprintf(stderr,"%s\n",m);exit(1);}

// Host-app global singletons expected by libmsrv_mmbrowser_ipc (chicken
// provides these). Start NULL; filled only if a code path dereferences them.
void *pFactoryManager;
void *pAudioManager;
void *pPvrManager;

// ST_MEDIA_BROWSER_INIT ~176 bytes, layout recovered from chicken @0x1ac210
struct MBInit {
    uint32_t f00,f04,f08,f0c,f10;   // +0x00 five u32 = 17
    uint32_t f14;                    // +0x14 = 1000
    uint32_t f18;                    // +0x18 = 1024 (block size)
    uint32_t f1c,f20,f24,f28;        // +0x1c.. = 3000,5000,32,5000
    uint32_t f2c,f30,f34;            // +0x2c.. = 0
    uint32_t f38,f3c;                // +0x38=1366 +0x3c=768
    uint32_t f40,f44,f48,f4c,f50,f54,f58,f5c,f60; // +0x40..+0x60
    const char* ext[18];             // +0x64.. extension lists (17 used + pad)
    uint32_t fa8,fac;                // +0xa8=3 +0xac=1
};

static void fill_init(struct MBInit*s){
    memset(s,0,sizeof(*s));
    s->f00=s->f04=s->f08=s->f0c=s->f10=17;
    s->f14=1000; s->f18=1024;
    s->f1c=3000; s->f20=5000; s->f24=32; s->f28=5000;
    s->f38=1366; s->f3c=768;
    s->f40=456;s->f44=256;s->f48=456;s->f4c=256;s->f50=456;s->f54=256;
    s->f58=456;s->f5c=256;s->f60=256;
    // extension lists (chicken order)
    s->ext[0]="BMP";
    s->ext[1]="JPG;JPEG;JPE;MPO";
    s->ext[2]="PNG";
    s->ext[3]="GIF";
    s->ext[4]="MP3";
    s->ext[5]="M4A;AAC;AC3";
    s->ext[6]="WAV";
    s->ext[7]="PCM";
    s->ext[8]="WMA;PYV";
    s->ext[9]="OGG";
    s->ext[10]="FLAC";
    s->ext[11]="WMV;PYV";
    s->ext[12]="MPG;MPE;VOB;DAT;BUK;MPEG";
    s->ext[13]="TS;TP;TRP;M2TS;SSIF";
    s->ext[14]="AVI;MP4;DIV;MOV;MKV;DIVX;FLV;ASF;3GP;WEBM";
    s->ext[15]="RM;RMV;RMVB";
    s->ext[16]="#x&aadd**TXT";
    s->fa8=3; s->fac=1;
}

int main(int argc,char**argv){
    setvbuf(stdout,NULL,_IONBF,0);
    // Preload base binder/manager libs into global scope so transitive deps
    // of libmsrv_mmbrowser_ipc (e.g. libpvrmanager -> AsBinderWrapper) resolve.
    const char*pre[] = {
        "libmdroid.so",
        "libsmaf.so",
        "libmmutils.so",
        "libSystemService.so",
        "libMStarSDK.so",
        "libMStarSDK_customer.so",
        "libtvoscommon.so",
        "libplayerimpl.so",
        "libvideoset.so",
        "libaudiomanager.so","libcecmanager.so","libcamanager.so",
        "libnetreadymanager.so","libchannelmanager.so","libcimanager.so",
        "libdatabasemanager.so","libdmxmanager.so","libepgmanager.so",
        "libfactorymanager.so","liblogomanager.so","libbluetoothmanager.so",
        "libmhlmanager.so","liboadmanager.so","libparentalcontrolmanager.so",
        "libpcmciamanager.so","libpicturemanager.so","libpipmanager.so",
        "libpvrmanager.so","libscanmanagerimpl.so","libscmanager.so",
        "libsubtitlemanager.so","libthirdpartytvmanager.so",
        "libthreedimensionmanager.so","libtimermanager.so",
        "libusbmassstoragemanager.so","libnetworkmanager.so",
        "libnetworkupgrademanager.so","libMountService.so","libVoldService.so",
        "libMBacktrace.so","libiniparser.so",
        NULL
    };
    for(int i=0;pre[i];i++){
        void*p=dlopen(pre[i],RTLD_NOW|RTLD_GLOBAL);
        printf("preload %-22s -> %s\n",pre[i],p?"OK":dlerror());
    }
    const char*lib="libmsrv_mmbrowser_ipc.so";
    void*h=dlopen(lib,RTLD_LAZY|RTLD_GLOBAL);
    if(!h){fprintf(stderr,"dlopen %s -> %s\n",lib,dlerror());return 1;}
    printf("dlopen OK\n");

    void*(*ctor)(void*)=dlsym(h,"_ZN17MSrv_MediaBrowserC1Ev");
    int(*Init)(void*,const void*)=dlsym(h,"_ZN17MSrv_MediaBrowser4InitEPK21ST_MEDIA_BROWSER_INIT");
    int(*Deinit)(void*)=dlsym(h,"_ZN17MSrv_MediaBrowser6DeinitEv");
    int(*SetDispWin)(void*,int,unsigned,unsigned,unsigned,unsigned char)=
        dlsym(h,"_ZN17MSrv_MediaBrowser16SetDisplayWindowE27EN_MEDIA_BROWSER_MEDIA_TYPEmmmmh");
    int(*PlayNext)(void*,int)=dlsym(h,"_ZN17MSrv_MediaBrowser12PlayNextFileE27EN_MEDIA_BROWSER_MEDIA_TYPE");
    int(*SetPlayMode)(void*,int,int)=dlsym(h,"_ZN17MSrv_MediaBrowser11SetPlayModeE27EN_MEDIA_BROWSER_MEDIA_TYPE26EN_MEDIA_BROWSER_PLAY_MODE");
    printf("ctor=%p Init=%p Deinit=%p SetDispWin=%p PlayNext=%p SetPlayMode=%p\n",
        ctor,Init,Deinit,SetDispWin,PlayNext,SetPlayMode);
    if(!ctor||!Init){fprintf(stderr,"missing syms\n");return 1;}

    void*obj=malloc(656);
    memset(obj,0,656);
    ctor(obj);
    printf("ctor done obj=%p\n",obj);

    struct MBInit st; fill_init(&st);
    int r=Init(obj,&st);
    printf("Init -> 0x%x\n",r);

    // try display window + play (media type guess: movie=?) iterate later
    if(SetDispWin) printf("SetDisplayWindow -> 0x%x\n", SetDispWin(obj,0,0,0,0,0));
    sleep(2);
    if(Deinit) Deinit(obj);
    return 0;
}
