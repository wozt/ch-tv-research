// dfbtest2 - DirectFB overlay PoC, dynamically linked vs TV glibc 2.18.
// Build: gcc -o dfbtest2 dfbtest2.c -I<dfb-include> -L/tmp/mslib -ldirectfb-1.4 ...
//        -L/tmp/rfs/root/lib + explicit libc-2.18 + dynamic-linker override.
// Usage: dfbtest2 [x y w h r g b] [seconds]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <directfb.h>

int main(int argc, char **argv){
    int x=100,y=100,w=400,h=300,secs=10;
    unsigned cr=255,cg=0,cb=0,ca=255;
    if(argc>=8){x=atoi(argv[1]);y=atoi(argv[2]);w=atoi(argv[3]);h=atoi(argv[4]);cr=atoi(argv[5]);cg=atoi(argv[6]);cb=atoi(argv[7]);}
    if(argc>=9){secs=atoi(argv[8]);}

    DFBResult ret;
    IDirectFB *dfb=NULL;
    IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;
    IDirectFBSurface *surf=NULL;

    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"DirectFBInit: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"DirectFBCreate: %s\n",DirectFBErrorString(ret));return 1;}
    printf("dfb ok\n");

    ret=dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    if(ret){fprintf(stderr,"GetDisplayLayer: %s\n",DirectFBErrorString(ret));goto out;}
    printf("layer ok\n");

    ret=layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    printf("SetCooperativeLevel(SHARED): %s\n",DirectFBErrorString(ret));

    DFBWindowDescription desc;
    memset(&desc,0,sizeof(desc));
    desc.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    desc.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    desc.width=w; desc.height=h;
    desc.pixelformat=DSPF_ARGB;
    desc.posx=x; desc.posy=y;

    ret=layer->CreateWindow(layer,&desc,&win);
    if(ret){fprintf(stderr,"CreateWindow: %s\n",DirectFBErrorString(ret));goto out;}
    printf("window ok %dx%d @%d,%d\n",w,h,x,y);

    ret=win->SetOpacity(win,0xCC);
    printf("SetOpacity(0xCC): %s\n",DirectFBErrorString(ret));

    ret=win->GetSurface(win,&surf);
    if(ret){fprintf(stderr,"GetSurface: %s\n",DirectFBErrorString(ret));goto out;}

    ret=surf->SetColor(surf,(u8)cr,(u8)cg,(u8)cb,(u8)ca);
    ret=surf->FillRectangle(surf,0,0,w,h);
    printf("fill: %s\n",DirectFBErrorString(ret));
    ret=surf->Flip(surf,NULL,0);
    printf("flip: %s\n",DirectFBErrorString(ret));
    fflush(stdout);

    for(int i=0;i<secs;i++){sleep(1);fflush(stdout);}

out:
    if(surf)surf->Release(surf);
    if(win)win->Release(win);
    if(layer)layer->Release(layer);
    if(dfb)dfb->Release(dfb);
    return 0;
}
