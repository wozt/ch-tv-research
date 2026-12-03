// dfbanim - animated DirectFB test pattern for CHiQ U43H7L
// Rotating-line divider (rotating_line engine, 20 sections) splits the
// screen: one side OPAQUE spectrum, other side TRANSLUCENT spectrum.
// The translucent zone sweeps around as the line rotates.
// FPS counter top-left (3x5 font). Target: 60 fps.
// Usage: dfbanim [seconds]   (0 = run forever)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <math.h>
#include <directfb.h>
#include "rotating_line/curve.h"

/* ---------- 3x5 font for "0123456789FPS:" ---------- */
static const unsigned char FONT[14][5]={
 {0x7,0x5,0x5,0x5,0x7}, /*0*/ {0x2,0x6,0x2,0x2,0x7}, /*1*/ {0x7,0x1,0x7,0x4,0x7}, /*2*/
 {0x7,0x1,0x7,0x1,0x7}, /*3*/ {0x5,0x5,0x7,0x1,0x1}, /*4*/ {0x7,0x4,0x7,0x1,0x7}, /*5*/
 {0x7,0x4,0x7,0x5,0x7}, /*6*/ {0x7,0x1,0x2,0x2,0x2}, /*7*/ {0x7,0x5,0x7,0x5,0x7}, /*8*/
 {0x7,0x5,0x7,0x1,0x7}, /*9*/ {0x2,0x5,0x7,0x5,0x2}, /*F*/ {0x7,0x4,0x4,0x4,0x4}, /*P*/
 {0x6,0x5,0x5,0x5,0x6}, /*S*/ {0x0,0x4,0x4,0x4,0x0}, /*:*/
};
static int glyph_idx(char c){
    if(c>='0'&&c<='9')return c-'0';
    if(c=='F')return 10;if(c=='P')return 11;if(c=='S')return 12;if(c==':')return 13;
    return -1;
}
/* draw string with per-char fill; scale sc */
static void draw_str(IDirectFBSurface*s,int x,int y,const char*t,int sc,
                     u8 r,u8 g,u8 b,u8 a){
    for(const char*p=t;*p;p++){
        int gi=glyph_idx(*p);if(gi<0){x+=4*sc;continue;}
        for(int gy=0;gy<5;gy++)for(int gx=0;gx<3;gx++){
            int bit=(FONT[gi][gy]>>(2-gx))&1;
            if(bit){s->SetColor(s,r,g,b,a);s->FillRectangle(s,x+gx*sc,y+gy*sc,sc,sc);}
        }
        x+=4*sc;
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

    /* ---- config: 20 sections, rotating divider ---- */
    proto_config_defaults(&g_cfg);
    g_cfg.section_count=20;
    g_cfg.rotation_speed=14.0f;   /* deg/s */
    g_cfg.line_width=2.0f;
    g_cfg.show_divider=true;
    static const ProtoFormula F[20]={
        PROTO_SINE,PROTO_FOURIER,PROTO_TROCHOID,PROTO_CHIRP,PROTO_SPIRAL,
        PROTO_FERMAT_SPIRAL,PROTO_METROID_LIGHTNING,PROTO_TRIANGLE,
        PROTO_FRACTAL,PROTO_HARMONIC_FRACTAL,PROTO_SPATIAL_WAVE,
        PROTO_WOLFRAM_HALFTURN,PROTO_PINCHED_ROPE,PROTO_FERMAT_TWIST,
        PROTO_METROID_EIGHT,PROTO_FERMAT_ROUND,PROTO_LIGHTNING,
        PROTO_FERMAT_TALL,PROTO_SPATIAL_LIGHTNING,PROTO_STRAIGHT};
    for(int i=0;i<20;i++){
        ProtoSection*s=&g_cfg.sections[i];
        s->formula=PROTO_SINE;
        s->amplitude=10.0f+8.0f*((i*37)%5)/4.0f; /* 10..24 proto px */
        s->cycles=2.0f+(i%4)*0.75f;
        s->phase_speed=0.10f+0.03f*(i%7);
        s->animated=false;s->loop=false;s->transition_count=0;
    }
    proto_animation_init(&g_anim,&g_cfg);
    proto_make_frame(&g_cfg,&g_anim,&g_frame);

    /* ---- render loop ---- */
    struct timeval tv0,tv1;
    gettimeofday(&tv0,NULL);
    double t_start=tv0.tv_sec+tv0.tv_usec*1e-6;
    double last=t_start, fps=0;long fc=0;double fps_t=last;
    int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        float dt=(float)(now-last);last=now;
        proto_animation_tick(&g_anim,&g_cfg,dt);
        proto_make_frame(&g_cfg,&g_anim,&g_frame);
        frame++;

        /* classify proto pixels into runs: -1 translucent, 0 line, +1 opaque */
        const int PW=PROTO_WIDTH,PH=PROTO_HEIGHT;
        for(int py=0;py<PH;py++){
            int sy=(py*H)/PH, sh=(H+PH-1)/PH;
            int x=0;
            while(x<PW){
                float sd=proto_signed_side(&g_frame,x+0.5f,py+0.5f);
                int cls = sd==0.0f?0:(sd<0?-1:1);
                if(sd!=0.0f && fabsf(sd)<0.6f) cls=0; /* on the line */
                int x2=x+1;
                while(x2<PW){
                    float s2=proto_signed_side(&g_frame,x2+0.5f,py+0.5f);
                    int c2=s2==0.0f?0:(s2<0?-1:1);
                    if(s2!=0.0f&&fabsf(s2)<0.6f)c2=0;
                    if(c2!=cls)break;x2++;
                }
                int sx=(x*W)/PW, sw=((x2*W)/PW)-sx; if(sw<1)sw=1;
                double hue=(double)(x+x2)*0.5*(360.0/PW);
                u8 r,g,b;hsv2rgb(hue,&r,&g,&b);
                if(cls==0){surf->SetColor(surf,255,255,255,255);}
                else if(cls<0){surf->SetColor(surf,r,g,b,110);}  /* translucent */
                else{surf->SetColor(surf,r,g,b,255);}          /* opaque */
                surf->FillRectangle(surf,sx,sy,sw,sh);
                x=x2;
            }
        }
        /* FPS counter top-left */
        fc++;if(now-fps_t>=1.0){fps=fc/(now-fps_t);fc=0;fps_t=now;}
        char buf[16];snprintf(buf,16,"FPS:%02d",(int)fps+1);
        /* clear counter area then draw */
        surf->SetColor(surf,0,0,0,160);surf->FillRectangle(surf,8,8,120,28);
        draw_str(surf,12,11,buf,3,0,255,0,255);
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
