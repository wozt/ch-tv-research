// dfbtest - minimal DirectFB overlay PoC for CHiQ U43H7L
// Static binary + dlopen("/mslib/libdirectfb-1.4.so.0") to dodge the
// soft-float/glibc-2.18 ABI issues of the stock toolchain.
// Usage: dfbtest [x y w h r g b] [seconds]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <directfb.h>

static DFBResult (*pDirectFBInit)(int*,char**);
static DFBResult (*pDirectFBCreate)(IDirectFB**);
static const char* (*pErrStr)(DFBResult);

int main(int argc, char **argv){
    int x=100,y=100,w=400,h=300,secs=10;
    unsigned cr=255,cg=0,cb=0,ca=255;
    if(argc>=8){x=atoi(argv[1]);y=atoi(argv[2]);w=atoi(argv[3]);h=atoi(argv[4]);cr=atoi(argv[5]);cg=atoi(argv[6]);cb=atoi(argv[7]);}
    if(argc>=9){secs=atoi(argv[8]);}

    void*hd=dlopen("/mslib/libdirectfb-1.4.so.0",RTLD_NOW|RTLD_GLOBAL);
    if(!hd){fprintf(stderr,"dlopen: %s\n",dlerror());return 1;}
    pDirectFBInit=dlsym(hd,"DirectFBInit");
    pDirectFBCreate=dlsym(hd,"DirectFBCreate");
    pErrStr=dlsym(hd,"DirectFBErrorString");
    if(!pDirectFBInit||!pDirectFBCreate){fprintf(stderr,"dlsym fail\n");return 1;}
    printf("libdirectfb loaded\n");

    DFBResult ret;
    IDirectFB *dfb=NULL;
    IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;
    IDirectFBSurface *surf=NULL;

    ret=pDirectFBInit(&argc,argv);
    if(ret){fprintf(stderr,"DirectFBInit: %s\n",pErrStr?pErrStr(ret):"?");return 1;}
    ret=pDirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"DirectFBCreate: %s\n",pErrStr?pErrStr(ret):"?");return 1;}
    printf("dfb ok\n");

    ret=dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    if(ret){fprintf(stderr,"GetDisplayLayer: %s\n",pErrStr?pErrStr(ret):"?");goto out;}
    printf("layer ok\n");

    ret=layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    printf("SetCooperativeLevel(SHARED): %s\n",pErrStr?pErrStr(ret):"?");

    DFBWindowDescription desc;
    memset(&desc,0,sizeof(desc));
    desc.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    desc.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    desc.width=w; desc.height=h;
    desc.pixelformat=DSPF_ARGB;
    desc.posx=x; desc.posy=y;

    ret=layer->CreateWindow(layer,&desc,&win);
    if(ret){fprintf(stderr,"CreateWindow: %s\n",pErrStr?pErrStr(ret):"?");goto out;}
    printf("window ok %dx%d @%d,%d\n",w,h,x,y);

    ret=win->SetOpacity(win,0xCC);
    printf("SetOpacity(0xCC): %s\n",pErrStr?pErrStr(ret):"?");

    ret=win->GetSurface(win,&surf);
    if(ret){fprintf(stderr,"GetSurface: %s\n",pErrStr?pErrStr(ret):"?");goto out;}

    ret=surf->SetColor(surf,(u8)cr,(u8)cg,(u8)cb,(u8)ca);
    ret=surf->FillRectangle(surf,0,0,w,h);
    printf("fill: %s\n",pErrStr?pErrStr(ret):"?");
    ret=surf->Flip(surf,NULL,0);
    printf("flip: %s\n",pErrStr?pErrStr(ret):"?");
    fflush(stdout);

    for(int i=0;i<secs;i++){sleep(1);fflush(stdout);}

out:
    if(surf)surf->Release(surf);
    if(win)win->Release(win);
    if(layer)layer->Release(layer);
    if(dfb)dfb->Release(dfb);
    return 0;
}
