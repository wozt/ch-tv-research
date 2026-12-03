// dfbpattern - fullscreen test pattern for CHiQ U43H7L
// Top half: translucent spectrum, bottom half: opaque spectrum.
// Shows DirectFB alpha blending over the live UI.
// Usage: dfbpattern [seconds]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <directfb.h>

/* HSV->RGB, s=v=1 */
static void hsv2rgb(double h,double s,double v,u8*r,u8*g,u8*b){
    double c=v*s,x=c*(1-fabs(fmod(h/60.0,2)-1)),m=v-c;
    double rr,gg,bb;
    if(h<60){rr=c;gg=x;bb=0;}else if(h<120){rr=x;gg=c;bb=0;}
    else if(h<180){rr=0;gg=c;bb=x;}else if(h<240){rr=0;gg=x;bb=c;}
    else if(h<300){rr=x;gg=0;bb=c;}else{rr=c;gg=0;bb=x;}
    *r=(u8)((rr+m)*255);*g=(u8)((gg+m)*255);*b=(u8)((bb+m)*255);
}

int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):10;
    DFBResult ret;
    IDirectFB *dfb=NULL;
    IDirectFBDisplayLayer *layer=NULL;
    IDirectFBScreen *screen=NULL;
    IDirectFBWindow *win=NULL;
    IDirectFBSurface *surf=NULL;

    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"DirectFBInit: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"DirectFBCreate: %s\n",DirectFBErrorString(ret));return 1;}
    printf("dfb ok\n");fflush(stdout);

    ret=dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    if(ret){fprintf(stderr,"GetDisplayLayer: %s\n",DirectFBErrorString(ret));goto out;}

    /* query real layer size */
    DFBDisplayLayerConfig cfg;
    layer->GetConfiguration(layer,&cfg);
    int W=cfg.width,H=cfg.height;
    printf("layer %dx%d\n",W,H);fflush(stdout);

    ret=layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    printf("coop: %s\n",DirectFBErrorString(ret));fflush(stdout);

    DFBWindowDescription desc;
    memset(&desc,0,sizeof(desc));
    desc.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    desc.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    desc.width=W; desc.height=H;
    desc.pixelformat=DSPF_ARGB;
    desc.posx=0; desc.posy=0;

    ret=layer->CreateWindow(layer,&desc,&win);
    if(ret){fprintf(stderr,"CreateWindow: %s\n",DirectFBErrorString(ret));goto out;}
    printf("window %dx%d\n",W,H);fflush(stdout);

    win->SetOpacity(win,255);
    ret=win->GetSurface(win,&surf);
    if(ret){fprintf(stderr,"GetSurface: %s\n",DirectFBErrorString(ret));goto out;}

    /* per-bar alpha via SetColor won't vary alpha per-rect, so use
       SetColor(r,g,b,a) once per bar then FillRectangle. */
    const int NBARS=24;
    int half=H/2;
    for(int i=0;i<NBARS;i++){
        double hue=(360.0*i)/NBARS;
        u8 r,g,b; hsv2rgb(hue,1.0,1.0,&r,&g,&b);
        int bw=W/NBARS;
        int x0=i*bw, x1=(i==NBARS-1)?W:x0+bw;
        /* bottom half: opaque */
        surf->SetColor(surf,r,g,b,255);
        surf->FillRectangle(surf,x0,half,x1-x0,half);
        /* top half: translucent */
        surf->SetColor(surf,r,g,b,110);
        surf->FillRectangle(surf,x0,0,x1-x0,half);
    }
    /* gray/white/black checkers at bottom for alpha reference */
    for(int y=0;y<8;y++)for(int x=0;x<16;x++){
        u8 v=((x+y)&1)?255:0;
        surf->SetColor(surf,v,v,v,255);
        surf->FillRectangle(surf,x*(W/16),H-32+(y*4),W/16,4);
    }
    ret=surf->Flip(surf,NULL,0);
    printf("flip: %s\n",DirectFBErrorString(ret));fflush(stdout);

    for(int i=0;i<secs;i++){sleep(1);fflush(stdout);}

out:
    if(surf)surf->Release(surf);
    if(win)win->Release(win);
    if(layer)layer->Release(layer);
    if(dfb)dfb->Release(dfb);
    return 0;
}
