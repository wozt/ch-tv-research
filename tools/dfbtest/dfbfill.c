// dfbfill - isolate Lock/Flip cost: solid fullscreen direct writes
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <stdint.h>
#include <directfb.h>
typedef uint8_t u8; typedef uint32_t u32;
int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):10;
    DFBResult ret;IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;
    ret=DirectFBInit(&argc,(char***)&argv);
    ret=DirectFBCreate(&dfb);
    dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    DFBDisplayLayerConfig lcfg;layer->GetConfiguration(layer,&lcfg);
    int W=lcfg.width,H=lcfg.height;
    layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    DFBWindowDescription d;memset(&d,0,sizeof(d));
    d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    d.width=W;d.height=H;d.pixelformat=DSPF_ARGB;d.posx=0;d.posy=0;
    ret=layer->CreateWindow(layer,&d,&win);
    win->SetOpacity(win,255);
    win->GetSurface(win,&surf);
    printf("dfbfill %dx%d\n",W,H);fflush(stdout);
    struct timeval tv0,tv1;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,last=t0,fps=0,fps_t=t0;long fc=0;int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        void*base=NULL;int pitch=0;
        ret=surf->Lock(surf,DSLF_WRITE,&base,&pitch);
        if(ret){fprintf(stderr,"lock:%s\n",DirectFBErrorString(ret));break;}
        /* column-major strided writes like dfbanim */
        for(int px=0;px<W;px++){
            u32 c=0xFF000000u|(px*255/W)<<16;
            for(int y=0;y<H;y++)((u32*)((char*)base+y*pitch))[px]=c;
        }
        surf->Unlock(surf);
        ret=surf->Flip(surf,NULL,0);
        fc++;if(now-fps_t>=1.0){fps=fc/(now-fps_t);fc=0;fps_t=now;printf("FPS=%.1f frame=%d\n",fps,frame);fflush(stdout);}
        frame++;
        if(secs>0&&now-t0>=secs)break;
    }
    printf("done %d frames\n",frame);
    return 0;
}
