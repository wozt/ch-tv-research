// dfbanim - animated DirectFB test pattern for CHiQ U43H7L
// Rotating-line divider (rotating_line engine, metroidvania split config:
// METROID_HORIZONTAL + FERMAT_HORIZONTAL, 6 branches) splits the screen:
// one side OPAQUE spectrum, other side TRANSLUCENT spectrum.
// Rasterized per screen column at 1920x1080 (continuous signed_side,
// no proto-pixel blocking). FPS counter top-left. Target: 60 fps.
// Usage: dfbanim [seconds]   (0 = run forever)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <math.h>
#include <stdint.h>
#include <directfb.h>
#include "rotating_line/curve.h"
typedef uint8_t u8; typedef uint32_t u32;

/* ---------- font8x8 bitmap font (public domain) ---------- */
#include "font8x8_basic.h"
/* draw string, scale sc (each font pixel = sc x sc) */
static void draw_str(IDirectFBSurface*s,int x,int y,const char*t,int sc,
                     u8 r,u8 g,u8 b,u8 a){
    for(const char*p=t;*p;p++){
        unsigned char c=(unsigned char)*p;
        if(c>=128){x+=9*sc;continue;}
        for(int gy=0;gy<8;gy++){
            unsigned char row=(unsigned char)font8x8_basic[c][gy];
            for(int gx=0;gx<8;gx++)
                if(row&(0x80>>gx)){s->SetColor(s,r,g,b,a);s->FillRectangle(s,x+gx*sc,y+gy*sc,sc,sc);}
        }
        x+=9*sc;
    }
}

/* hsv->rgb */
static void hsv2rgb(double h,u8*r,u8*g,u8*b){
    double c=1.0,x=c*(1-fabs(fmod(h/60.0,2)-1)),m=0.0,rr,gg,bb;
    if(h<60){rr=c;gg=x;bb=0;}else if(h<120){rr=x;gg=c;bb=0;}
    else if(h<180){rr=0;gg=c;bb=x;}else if(h<240){rr=0;gg=x;bb=c;}
    else if(h<300){rr=x;gg=0;bb=c;}else{rr=c;gg=0;bb=x;}
    *r=(u8)(rr*255);*g=(u8)(gg*255);*b=(u8)(bb*255);
}

static ProtoConfig g_cfg;
static ProtoAnimation g_anim;
static ProtoFrame g_frame;

int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):0;
    DFBResult ret;
    IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;

    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"init: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"create: %s\n",DirectFBErrorString(ret));return 1;}
    dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    DFBDisplayLayerConfig lcfg;layer->GetConfiguration(layer,&lcfg);
    int W=lcfg.width,H=lcfg.height;
    layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    DFBWindowDescription d;memset(&d,0,sizeof(d));
    d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    d.width=W;d.height=H;d.pixelformat=DSPF_ARGB;d.posx=0;d.posy=0;
    ret=layer->CreateWindow(layer,&d,&win);
    if(ret){fprintf(stderr,"win: %s\n",DirectFBErrorString(ret));goto out;}
    win->SetOpacity(win,255);
    win->GetSurface(win,&surf);
    printf("dfbanim %dx%d secs=%d\n",W,H,secs);fflush(stdout);

    /* ---- config: metroidvania split (2 sections) ---- */
    proto_config_defaults(&g_cfg);
    g_cfg.section_count=2;
    g_cfg.rotation_speed=10.0f;   /* deg/s, like mv_split */
    g_cfg.line_width=2.0f;
    g_cfg.show_divider=true;
    g_cfg.sections[0]=(ProtoSection){
        .formula=PROTO_METROID_HORIZONTAL,
        .amplitude=30.0f,
        .cycles=8.0f,               /* 8 cells: required range for FERMAT_HORIZONTAL */
        .phase_speed=0.2f,
        .stagger_delay=0.4f,
        .repeat_visible=true,
        .loop=true,
    };
    g_cfg.sections[1]=(ProtoSection){
        .formula=PROTO_FERMAT_HORIZONTAL,
        .amplitude=15.0f,
        .cycles=8.0f,
        .phase_speed=0.2f,
        .stagger_delay=0.4f,
        .spiral_layout=1,
        .repeat_visible=true,
        .loop=true,
    };
    proto_animation_init(&g_anim,&g_cfg);
    proto_make_frame(&g_cfg,&g_anim,&g_frame);

    /* ---- render loop ---- */
    struct timeval tv0,tv1;
    gettimeofday(&tv0,NULL);
    double t_start=tv0.tv_sec+tv0.tv_usec*1e-6;
    double last=t_start, fps=0;long fc=0;double fps_t=last;
    int frame=0;
    const int PW=PROTO_WIDTH,PH=PROTO_HEIGHT;
    const int NC=96;           /* coarse proto-y samples per column */
    float bounds[32];          /* refined boundary y positions */
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        float dt=(float)(now-last);last=now;
        /* tick in <=0.1s chunks so animation stays realtime at low fps */
        while(dt>0.0f){float c=dt>0.1f?0.1f:dt;proto_animation_tick(&g_anim,&g_cfg,c);dt-=c;}
        proto_make_frame(&g_cfg,&g_anim,&g_frame);
        frame++;

        /* direct pixel writes: Lock once, fill u32 spans per column */
        void *base=NULL;int pitch=0;
        ret=surf->Lock(surf,DSLF_WRITE,&base,&pitch);
        if(ret){fprintf(stderr,"lock: %s\n",DirectFBErrorString(ret));goto out;}
        for(int px=0;px<W;px++){
            float fx=(float)(px+0.5)*PW/W;
            double hue=(double)(px+0.5)*(360.0/W);
            u8 r,g,b;hsv2rgb(hue,&r,&g,&b);
            u32 colT=((u32)110<<24)|((u32)r<<16)|((u32)g<<8)|b;
            u32 colO=((u32)255<<24)|((u32)r<<16)|((u32)g<<8)|b;
            /* coarse scan for sign changes along proto-y */
            int nb=0,prev=(proto_signed_side(&g_frame,fx,0.5f*PH/NC)<0)?-1:1;
            for(int j=1;j<=NC;j++){
                float y1=(float)j*PH/NC;
                int s=(proto_signed_side(&g_frame,fx,y1)<0)?-1:1;
                if(s!=prev&&nb<32){
                    /* bisect between y0=(j-1)*PH/NC and y1 */
                    float ya=(float)(j-1)*PH/NC,yb=y1;
                    int sa=prev;
                    for(int it=0;it<10;it++){
                        float ym=(ya+yb)*0.5f;
                        int sm=(proto_signed_side(&g_frame,fx,ym)<0)?-1:1;
                        if(sm==sa)ya=ym;else yb=ym;
                    }
                    bounds[nb++]=(ya+yb)*0.5f;
                }
                prev=s;
            }
            /* fill segments between boundaries; cls alternates from top */
            int cls=(proto_signed_side(&g_frame,fx,0.25f*PH/NC)<0)?-1:1;
            float y0=0.0f;
            for(int k=0;k<=nb;k++){
                float y1=k<nb?bounds[k]:(float)PH;
                int sy=(int)(y0*H/PH),sh=(int)(y1*H/PH)-sy;
                u32 col=cls<0?colT:colO;
                for(int yy=sy;yy<sy+sh&&yy<H;yy++)
                    ((u32*)((char*)base+yy*pitch))[px]=col;
                cls=-cls;y0=y1;
            }
        }
        surf->Unlock(surf);
        /* FPS counter top-left */
        fc++;if(now-fps_t>=1.0){fps=fc/(now-fps_t);fc=0;fps_t=now;}
        char buf[16];snprintf(buf,16,"FPS:%02d",(int)fps);
        surf->SetColor(surf,0,0,0,160);surf->FillRectangle(surf,8,8,300,80);
        draw_str(surf,16,18,buf,4,0,255,0,255);
        ret=surf->Flip(surf,NULL,0);
        if(ret)fprintf(stderr,"flip: %s\n",DirectFBErrorString(ret));

        if(secs>0 && now-t_start>=secs)break;
    }
    printf("done %d frames\n",frame);fflush(stdout);
out:
    if(surf)surf->Release(surf);if(win)win->Release(win);
    if(layer)layer->Release(layer);if(dfb)dfb->Release(dfb);
    return 0;
}
