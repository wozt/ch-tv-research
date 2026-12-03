// dfbtest3 - isolate visibility: big window, opaque halves, no per-pixel alpha
// usage: dfbtest3 x y w h secs
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <directfb.h>

int main(int argc,char**argv){
    int x=60,y=60,w=1800,h=960,secs=15;
    if(argc>=6){x=atoi(argv[1]);y=atoi(argv[2]);w=atoi(argv[3]);h=atoi(argv[4]);secs=atoi(argv[5]);}
    DFBResult ret;IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;
    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret)return 1;
    ret=DirectFBCreate(&dfb);if(ret){fprintf(stderr,"create: %s\n",DirectFBErrorString(ret));return 1;}
    dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    DFBWindowDescription d;memset(&d,0,sizeof(d));
    d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    d.width=w;d.height=h;d.pixelformat=DSPF_ARGB;d.posx=x;d.posy=y;
    ret=layer->CreateWindow(layer,&d,&win);
    if(ret){fprintf(stderr,"win: %s\n",DirectFBErrorString(ret));goto out;}
    printf("win %dx%d @%d,%d\n",w,h,x,y);fflush(stdout);
    win->SetOpacity(win,255);
    win->GetSurface(win,&surf);
    /* top half solid red, bottom half solid blue — opaque */
    surf->SetColor(surf,255,0,0,255);surf->FillRectangle(surf,0,0,w,h/2);
    surf->SetColor(surf,0,0,255,255);surf->FillRectangle(surf,0,h/2,w,h-h/2);
    ret=surf->Flip(surf,NULL,0);
    printf("flip: %s\n",DirectFBErrorString(ret));fflush(stdout);
    for(int i=0;i<secs;i++){sleep(1);fflush(stdout);}
out:
    if(surf)surf->Release(surf);if(win)win->Release(win);
    if(layer)layer->Release(layer);if(dfb)dfb->Release(dfb);
    return 0;
}
