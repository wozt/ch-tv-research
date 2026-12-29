// dfb2i - interactive overlay for CHiQ U43H7L (soft-float/softfp build)
// Clone of dfbegl2 (rainbow + FPS) PLUS:
//   - resolution text next to the FPS counter (top-left)
//   - center panel: icon + name of the last remote key pressed,
//     fed by irserv via /tmp/irserv_key (keycode decimal)
//   - while running, irserv swallows ALL keys (stock muted) - exit
//     with the Netflix/menu key (irserv kills us) or SIGTERM.
// Usage: dfb2i [options]   (same options as dfbegl2)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <getopt.h>
#include <sys/time.h>
#include <math.h>
#include <stdint.h>
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include "font8x8_basic.h"
#ifdef PSO_PATTERN
#include <signal.h>
static volatile sig_atomic_t request_exit;
static void pattern_stop(int sig){request_exit=sig;}
#endif

static void usage(FILE*f,const char*p){
    fprintf(f,
"usage: %s [options]\n"
"\n"
"CHiQ U43H7L interactive overlay (dfb2i) - rainbow + FPS + resolution,\n"
"center panel shows last remote key (icon+name) from /tmp/irserv_key.\n"
"Requires the MSLib LD_LIBRARY_PATH (see findings.md).\n"
"\n"
"options (long --opt or short -o form):\n"
"  --time SEC, -t SEC       duration in seconds, 0 = infinite (default 0)\n"
"  --width PX, -w PX       window width px, height = 16:9 (0 = full layer)\n"
"  --dlid N, -d N          display layer: 0 = 1080p@~30fps, 1 = 720p@60fps,\n"
"                          -1 = enumerate layers and exit (default 0)\n"
"  --info, -i              dump layer description + sources, keep running\n"
"  --parity N, -p N        field parity test (0/1)\n"
"  --buffermode N, -b N    buffermode override test\n"
"  --coop N, -c N          cooperative level 0-2 (1=EXCLUSIVE, 2=ADMIN)\n"
"  --keyfile PATH, -k PATH last-key file (default /tmp/irserv_key)\n"
"  --help, -h              show this help\n"
"\n"
"legacy positional form still works:\n"
"  %s [secs] [width] [dlid] [info] [parity] [buffermode] [coop]\n"
"  e.g. %s 60 0 1   =  60 s, full size, DLID 1 (the 60 fps layer)\n"
"\n"
"--dfb:* arguments are passed through to DirectFB untouched.\n",
        p,p,p);
}

typedef uint8_t u8; typedef uint32_t u32;

/* ---------- tiny CPU rasterizer (ARGB bitmap) ---------- */
typedef struct { int w,h; u32 *px; } Bmp;
static void bmp_init(Bmp*b,int w,int h){b->w=w;b->h=h;b->px=calloc((size_t)w*h,4);}
static void bmp_free(Bmp*b){free(b->px);b->px=NULL;}
static inline void bmp_put(Bmp*b,int x,int y,u32 c){
    if(x<0||y<0||x>=b->w||y>=b->h)return;
    u32 a=(c>>24)&255,d=(c>>24)&255;
    u32 *p=&b->px[y*b->w+x],d0=*p;
    /* src-over blend */
    u32 da=(d0>>24)&255;
    u32 oa=a+da*(255-a)/255;
    if(oa==0){*p=0;return;}
    u32 r=(((c>>16)&255)*a+((d0>>16)&255)*da*(255-a)/255)/oa;
    u32 g=(((c>>8)&255)*a+((d0>>8)&255)*da*(255-a)/255)/oa;
    u32 bl=((c&255)*a+((d0&255)*da*(255-a)/255))/oa;
    *p=(oa<<24)|(r<<16)|(g<<8)|bl;
}
static void bmp_hline(Bmp*b,int x0,int x1,int y,u32 c){if(x0>x1){int t=x0;x0=x1;x1=t;}for(int x=x0;x<=x1;x++)bmp_put(b,x,y,c);}
static void bmp_vline(Bmp*b,int x,int y0,int y1,u32 c){if(y0>y1){int t=y0;y0=y1;y1=t;}for(int y=y0;y<=y1;y++)bmp_put(b,x,y,c);}
static void bmp_line(Bmp*b,int x0,int y0,int x1,int y1,u32 c){
    int dx=abs(x1-x0),dy=-abs(y1-y0),sx=x0<x1?1:-1,sy=y0<y1?1:-1,err=dx+dy;
    for(;;){bmp_put(b,x0,y0,c);if(x0==x1&&y0==y1)break;int e2=2*err;if(e2>=dy){err+=dy;x0+=sx;}if(e2<=dx){err+=dx;y0+=sy;}}
}
static void bmp_rect(Bmp*b,int x,int y,int w,int h,u32 c){ /* outline */
    bmp_hline(b,x,x+w-1,y,c);bmp_hline(b,x,x+w-1,y+h-1,c);
    bmp_vline(b,x,y,y+h-1,c);bmp_vline(b,x+w-1,y,y+h-1,c);
}
static void bmp_fillrect(Bmp*b,int x,int y,int w,int h,u32 c){
    for(int j=y;j<y+h;j++)bmp_hline(b,x,x+w-1,j,c);
}
static void bmp_circle(Bmp*b,int cx,int cy,int r,u32 c){ /* outline, midpoint */
    int x=r,y=0,err=1-r;
    while(x>=y){
        bmp_put(b,cx+x,cy+y,c);bmp_put(b,cx+y,cy+x,c);
        bmp_put(b,cx-y,cy+x,c);bmp_put(b,cx-x,cy+y,c);
        bmp_put(b,cx-x,cy-y,c);bmp_put(b,cx-y,cy-x,c);
        bmp_put(b,cx+y,cy-x,c);bmp_put(b,cx+x,cy-y,c);
        y++;if(err<0)err+=2*y+1;else{x--;err+=2*(y-x)+1;}
    }
}
static void bmp_fillcircle(Bmp*b,int cx,int cy,int r,u32 c){
    for(int y=-r;y<=r;y++){int dx=(int)sqrtf((float)(r*r-y*y));bmp_hline(b,cx-dx,cx+dx,cy+y,c);}
}
static void bmp_tri(Bmp*b,int x0,int y0,int x1,int y1,int x2,int y2,u32 c){ /* filled */
    int miny=y0<y1?(y0<y2?y0:y2):(y1<y2?y1:y2);
    int maxy=y0>y1?(y0>y2?y0:y2):(y1>y2?y1:y2);
    for(int y=miny;y<=maxy;y++){
        float xs[3];int n=0;
        /* edge intersections */
        int e[3][4]={{x0,y0,x1,y1},{x1,y1,x2,y2},{x2,y2,x0,y0}};
        for(int i=0;i<3;i++){
            int ya=e[i][1],yb=e[i][3];
            if((y>=ya&&y<yb)||(y>=yb&&y<ya)){
                float t=(float)(y-ya)/(yb-ya);xs[n++]=e[i][0]+t*(e[i][2]-e[i][0]);
            }
        }
        if(n==2){if(xs[0]>xs[1]){float t=xs[0];xs[0]=xs[1];xs[1]=t;}
            bmp_hline(b,(int)xs[0],(int)xs[1],y,c);}
    }
}
/* font8x8_basic stores glyphs LSB-left (verified on TV: MSB-first renders
   mirrored letters like Ǝ). bmp_text must read bit (1<<col). */
static int bmp_text(Bmp*b,int x,int y,const char*s,int sc,u32 c){
    int cx=x;
    for(const char*p=s;*p;p++){
        int ch=(unsigned char)*p;
        if(ch<32||ch>126)ch='?';
        for(int r=0;r<8;r++)for(int col=0;col<8;col++)
            if(font8x8_basic[ch][r]&(1<<col))
                bmp_fillrect(b,cx+col*sc,y+r*sc,sc,sc,c);
        cx+=9*sc;
    }
    return cx-x- sc; /* width incl spacing */
}
static int bmp_text_w(const char*s,int sc){return (int)strlen(s)*9*sc-sc;}

/* ---------- key table: keycode -> label, icon, color ---------- */
#define IC_KEY 0
#define IC_DIGIT 1
#define IC_OK 2
#define IC_EPG 3
#define IC_GEAR 4
#define IC_MUTE 5
#define IC_CONTRAST 6
#define IC_POWER 7
#define IC_SOURCE 8
#define IC_MENU 9
#define IC_INFO 10
#define IC_LIST 11
#define IC_UP 12
#define IC_DOWN 13
#define IC_LEFT 14
#define IC_RIGHT 15
#define IC_VOLP 16
#define IC_VOLM 17
#define IC_CHP 18
#define IC_CHM 19
#define IC_TRACK 20
#define IC_EXIT 21
#define IC_PAUSE 22
#define IC_PLAY 23
#define IC_STOP 24
#define IC_REC 25
#define IC_FF 26
#define IC_RW 27
#define IC_PREV 28
#define IC_NEXT 29
#define IC_COLOR 30
#define IC_APP 31
#define IC_GLOBE 32
#define IC_TTX 33
#define IC_PIP 34
#define IC_SPK 35

typedef struct { int keycode; const char*name; int icon; u32 color; const char*sub; } KeyEnt;
static const KeyEnt keytab[]={
    {2,"1",IC_DIGIT,0xffe0e0e0,NULL},{3,"2",IC_DIGIT,0xffe0e0e0,NULL},
    {4,"3",IC_DIGIT,0xffe0e0e0,NULL},{5,"4",IC_DIGIT,0xffe0e0e0,NULL},
    {6,"5",IC_DIGIT,0xffe0e0e0,NULL},{7,"6",IC_DIGIT,0xffe0e0e0,NULL},
    {8,"7",IC_DIGIT,0xffe0e0e0,NULL},{9,"8",IC_DIGIT,0xffe0e0e0,NULL},
    {10,"9",IC_DIGIT,0xffe0e0e0,NULL},{11,"0",IC_DIGIT,0xffe0e0e0,NULL},
    {28,"OK / ENTER",IC_OK,0xff40ff70,NULL},
    {365,"EPG",IC_EPG,0xff40c0ff,NULL},
    {73,"SETTINGS",IC_GEAR,0xffffa030,NULL},
    {113,"MUTE",IC_MUTE,0xffc0c0c0,NULL},
    {63,"P.MODE",IC_CONTRAST,0xffc080ff,NULL},
    {116,"POWER",IC_POWER,0xffff4040,NULL},
    {79,"SOURCE",IC_SOURCE,0xff5090ff,NULL},
    {468,"MENU",IC_MENU,0xffffff40,NULL},
    {358,"INFO",IC_INFO,0xff40c0ff,NULL},
    {395,"LIST",IC_LIST,0xff40c0ff,NULL},
    {103,"UP",IC_UP,0xff40e0ff,NULL},{108,"DOWN",IC_DOWN,0xff40e0ff,NULL},
    {105,"LEFT",IC_LEFT,0xff40e0ff,NULL},{106,"RIGHT",IC_RIGHT,0xff40e0ff,NULL},
    {115,"VOL +",IC_VOLP,0xffe0e0e0,NULL},{114,"VOL -",IC_VOLM,0xffe0e0e0,NULL},
    {402,"CH +",IC_CHP,0xffe0e0e0,NULL},{403,"CH -",IC_CHM,0xffe0e0e0,NULL},
    {466,"I / II",IC_TRACK,0xffff60ff,NULL},
    {158,"BACKSPACE",IC_EXIT,0xffffa030,NULL},
    {174,"BACK",IC_EXIT,0xffffa030,NULL},
    {119,"PAUSE",IC_PAUSE,0xffffff40,NULL},
    {398,"RED",IC_COLOR,0xffff3030,"RED"},{399,"GREEN",IC_COLOR,0xff30ff30,"GREEN"},
    {400,"YELLOW",IC_COLOR,0xffffff30,"YELLOW"},{401,"BLUE",IC_COLOR,0xff3060ff,"BLUE"},
    {159,">>",IC_FF,0xff40e0ff,NULL},
    {168,"<<",IC_RW,0xff40e0ff,NULL},
    {82,"PRIME VIDEO",IC_APP,0xff60c0ff,"P"},
    {167,"RECORD",IC_REC,0xffff4040,NULL},
    {128,"STOP",IC_STOP,0xffff8040,NULL},
    {109,"YOUTUBE",IC_APP,0xffff4040,"YT"},
    {86,">>| NEXT",IC_NEXT,0xff40e0ff,NULL},
    {207,"PLAY",IC_PLAY,0xff40ff70,NULL},
    {104,"NETFLIX",IC_APP,0xffff3040,"N"},
    {89,"|<< PREV",IC_PREV,0xff40e0ff,NULL},
    {392,"S.MODE / AUDIO",IC_SPK,0xff40c0ff,NULL},
    {469,"USB / PIP",IC_PIP,0xffc0c0c0,NULL},
    {471,"BROWSER",IC_GLOBE,0xff5090ff,NULL}
};
static const KeyEnt*key_find(int kc){
    for(unsigned i=0;i<sizeof keytab/sizeof keytab[0];i++)
        if(keytab[i].keycode==kc)return &keytab[i];
    return NULL;
}

/* ---------- icon rasterizer: draws into icon box (size x size) ---------- */
static void icon_draw(Bmp*ic,int id,u32 col,const char*sub){
    int s=ic->w; /* square icon canvas */
    int m=s/8;   /* margin */
    u32 d=0x60000000; /* dim for secondary strokes */
    switch(id){
    case IC_DIGIT:{ /* keycap: rounded-ish rect + dot */
        bmp_rect(ic,m,m,s-2*m-1,s-2*m-1,col);
        bmp_fillcircle(ic,s/2,s/2,m*2,col);break;}
    case IC_OK:
        bmp_circle(ic,s/2,s/2,s/2-m-1,col);
        bmp_fillcircle(ic,s/2,s/2,m*2+1,col);break;
    case IC_EPG: /* 3x3 grid */
        for(int i=0;i<3;i++)for(int j=0;j<3;j++)
            bmp_rect(ic,m+i*(s-2*m)/3,m+j*(s-2*m)/3,(s-2*m)/3-2,(s-2*m)/3-2,col);
        break;
    case IC_GEAR:{ /* gear: circle + 8 teeth */
        bmp_circle(ic,s/2,s/2,s/3,col);
        for(int i=0;i<8;i++){double a=i*3.14159265/4;
            bmp_line(ic,s/2+(int)(s/2.6*cos(a)),s/2+(int)(s/2.6*sin(a)),
                        s/2+(int)(s/1.9*cos(a)),s/2+(int)(s/1.9*sin(a)),col);}
        bmp_fillcircle(ic,s/2,s/2,m*2,col);break;}
    case IC_MUTE: case IC_SPK:{ /* speaker + optional X */
        bmp_tri(ic,m,s/2,m,s-m,m+ (s-2*m)/2,s/2,col);
        bmp_fillrect(ic,m+(s-2*m)/2,s/3,(s-2*m)/6,s-s/3*2,col);
        if(id==IC_MUTE){bmp_line(ic,s-m-4,m+4,s-m-8,s-m-8,0xffff6060);
            bmp_line(ic,s-m-8,m+4,s-m-4,s-m-8,0xffff6060);}break;}
    case IC_CONTRAST: /* half-filled circle */
        bmp_circle(ic,s/2,s/2,s/2-m-1,col);
        bmp_fillcircle(ic,s/2,s/2,(s/2-m-1)*2/3,0x80000000);
        bmp_vline(ic,s/2,m+2,s-m-3,col);break;
    case IC_POWER:
        bmp_circle(ic,s/2,s/2+2,s/2-m-2,col);
        bmp_vline(ic,s/2,m+2,s/2-4,col);break;
    case IC_SOURCE:{ /* monitor + arrow in */
        bmp_rect(ic,m,m+4,s-2*m-4,s-2*m-8,col);
        bmp_vline(ic,s/2-4,s-m-1,s-m+3,col);bmp_hline(ic,s/2-8,s/2,s-m-1,col);
        bmp_line(ic,m+2,s/2-6,s/2,s/2-10,col);bmp_line(ic,s/2,s/2-10,s+m+2,s/2-6,col);
        break;}
    case IC_MENU:
        for(int i=0;i<3;i++)bmp_hline(ic,m,s-m,m+4+i*(s-2*m-8)/2-1,col);break;
    case IC_INFO:
        bmp_circle(ic,s/2,s/2,s/2-m-1,col);
        bmp_fillrect(ic,s/2-1,s/4,2,s/3,col);
        bmp_fillcircle(ic,s/2,s-m-4,m,col);break;
    case IC_LIST:
        for(int i=0;i<3;i++){int y=m+3+i*(s-2*m-6)/2;
            bmp_fillcircle(ic,m+3,y+2,m-1,col);bmp_hline(ic,m+8,s-m,y+2,col);}break;
    case IC_UP: case IC_DOWN: case IC_LEFT: case IC_RIGHT:
        break; /* real triangles drawn after the switch */
    case IC_VOLP: case IC_VOLM:{ /* speaker small + sign */
        icon_draw(ic,IC_SPK,col,NULL);
        bmp_fillrect(ic,s-m-5,s/2-1,10,2,0xffff4040);
        if(id==IC_VOLP)bmp_fillrect(ic,s-m-1,s/2-5,2,10,0xffff4040);
        break;}
    case IC_CHP: case IC_CHM:
        for(int i=0;i<2;i++){int y=m+2+i*(s-2*m-4)/3;
            bmp_line(ic,m,y,s/2-3,y+(s-2*m)/4,col);
            bmp_line(ic,m,y,s/2-3,y-(s-2*m)/4,col);}
        for(int i=0;i<2;i++){int y=s-m-2-i*(s-2*m-4)/3;
            bmp_line(ic,s-m,y,s/2+3,y-(s-2*m)/4,col);
            bmp_line(ic,s-m,y,s/2+3,y+(s-2*m)/4,col);}
        break;
    case IC_TRACK: /* two vertical bars I / II */
        bmp_fillrect(ic,s/3-3,m+2,6,s-2*m-4,col);
        bmp_fillrect(ic,2*s/3-3,m+2,6,s-2*m-4,col);break;
    case IC_EXIT: /* back arrow: shaft + head */
        bmp_line(ic,s-m-3,s/2,m+4,s/2,col);
        bmp_line(ic,m+4,s/2,m+10,m+2,col);
        bmp_line(ic,m+4,s/2,m+10,s-2,col);break;
    case IC_PLAY: bmp_tri(ic,m+2,s-m-2,s-m-2,m+2,s/2,s/2,col);break;
    case IC_PAUSE:
        bmp_fillrect(ic,s/3-4,m+2,8,s-2*m-4,col);
        bmp_fillrect(ic,2*s/3-4,m+2,8,s-2*m-4,col);break;
    case IC_STOP: bmp_fillrect(ic,s/3,m+2,s/3,s-2*m-4,col);break;
    case IC_REC:
        bmp_circle(ic,s/2,s/2,s/2-m-1,0xffff4040);
        bmp_fillcircle(ic,s/2,s/2,m*2+1,0xffff4040);break;
    case IC_FF: /* >>| */
        bmp_tri(ic,m+2,s/2,m+2,s-m-2,s/2-2,s/2,col);
        bmp_tri(ic,s/2+2,s/2,s/2+2,s-m-2,m+6,s/2,col);
        bmp_vline(ic,s-m-4,m+2,s-m-2,col);break;
    case IC_RW: /* |<< */
        bmp_vline(ic,m+2,m+2,s-m-2,col);
        bmp_tri(ic,s/2-2,s/2,s/2-2,s-m-2,m+6,s/2,col);
        bmp_tri(ic,s/2+6,s/2,s/2+6,s-m-2,s-m-2,s/2,col);break;
    case IC_PREV: /* |< */
        bmp_vline(ic,m+2,m+2,s-m-2,col);
        bmp_tri(ic,s/2+4,s/2,m+8,s-m-2,m+8,m+2,col);break;
    case IC_NEXT: /* >| */
        bmp_vline(ic,s-m-2,m+2,s-m-2,col);
        bmp_tri(ic,s/2-4,s/2,m+8,m+2,m+8,s-m-2,col);break;
    case IC_COLOR:{ /* 4-quadrant square, tinted by sub */
        int q=(s-2*m)/2;
        u32 cols[4]={0xffff3030,0xff30ff30,0xffffff30,0xff3060ff};
        bmp_fillrect(ic,m,m,q,q,cols[0]);bmp_fillrect(ic,m+q,m,q,q,cols[1]);
        bmp_fillrect(ic,m,m+q,q,q,cols[2]);bmp_fillrect(ic,m+q,m+q,q,q,cols[3]);
        bmp_rect(ic,m,m,s-2*m-1,s-2*m-1,0xff000000);break;}
    case IC_APP:{ /* rounded rect + big letter */
        bmp_rect(ic,m,m,s-2*m-1,s-2*m-1,col);
        char t[2]={sub?sub[0]:'K','\0'};
        int tw=bmp_text_w(t,4);
        Bmp tmp;bmp_init(&tmp,s,s);
        bmp_text(&tmp,(s-tw)/2,(s-8*4)/2,t,4,0xffffffff);
        for(int y=0;y<s;y++)for(int x=0;x<s;x++){
            u32 c=tmp.px[y*s+x];if((c>>24)&255)bmp_put(ic,x,y,c);}
        bmp_free(&tmp);break;}
    case IC_GLOBE:
        bmp_circle(ic,s/2,s/2,s/2-m-1,col);
        bmp_vline(ic,s/2,m+2,s-m-3,col);
        bmp_hline(ic,m+2,s-m-2,s/2,col);
        bmp_circle(ic,s/2,s/2,(s/2-m-1)*2/3,d);break;
    case IC_TTX: /* "TT" */
        bmp_text(ic,s/2-8*2,m+4,"TT",2,col);break;
    case IC_PIP:{ /* small rect inside big rect */
        bmp_rect(ic,m,m,s-2*m-1,s-2*m-1,col);
        int w=(s-2*m)/2;
        bmp_rect(ic,s-m-w,s-m-w,w,w,d);
        bmp_line(ic,m+3,s-m-3,s-m-3,m+3,d);break;}
    default: bmp_rect(ic,m,m,s-2*m-1,s-2*m-1,col);
        bmp_fillcircle(ic,s/2,s/2,m*2,col);break;
    }
    /* arrows: proper triangles (drawn after switch to override placeholder) */
    if(id==IC_UP||id==IC_DOWN||id==IC_LEFT||id==IC_RIGHT){
        int cx=s/2,cy=s/2,L=s-2*m-2;
        if(id==IC_UP){bmp_tri(ic,cx,m,cx-L,cy+L/2,cx+L,cy+L/2,col);}
        if(id==IC_DOWN){bmp_tri(ic,cx,s-m-1,cx-L,m+2,cx+L,m+2,col);}
        if(id==IC_LEFT){bmp_tri(ic,m,cy,cx+L/2,cy-L,cx+L/2,cy+L,col);}
        if(id==IC_RIGHT){bmp_tri(ic,s-m-1,cy,cx-L/2,cy-L,cx-L/2,cy+L,col);}
    }
}

/* ---------- shaders ---------- */
static const char *VS =
    "attribute vec2 a_pos;\n"
    "void main(){ gl_Position = vec4(a_pos, 0.0, 1.0); }\n";

static const char *FS =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform vec2 u_res;\n"
    "uniform float u_time;\n"
    "uniform float u_fps;\n"
    "uniform sampler2D u_resTex;\n"
    "uniform sampler2D u_panelTex;\n"
    "vec3 hsv2rgb(float h){\n"
    "    float a = h * 0.017453292519943295;\n"
    "    return 0.5 + 0.5 * cos(a + vec3(0.0, 2.0943951023931953, 4.1887902047863905));\n"
    "}\n"
    "float seg_code(float dv){\n"
    "    return dv==0.0?63.0:dv==1.0?6.0:dv==2.0?91.0:dv==3.0?79.0:\n"
    "           dv==4.0?102.0:dv==5.0?109.0:dv==6.0?125.0:dv==7.0?7.0:\n"
    "           dv==8.0?127.0:111.0;\n"
    "}\n"
    "void main(){\n"
    "    vec2 fc = gl_FragCoord.xy;\n"
    /* cheap reject: digit boxes occupy x<50, top 26px only */
    "    if (fc.x < 50.0 && fc.y > u_res.y - 26.0) {\n"
    "        float fh = floor(u_fps + 0.5);\n"
    "        for (int dgt=0; dgt<3; dgt++){\n"
    "            float dx = 8.0 + float(dgt)*14.0;\n"
    "            float lx = fc.x - dx;\n"
    "            float ly = fc.y - (u_res.y - 24.0);\n"
    "            if (lx>=0.0 && lx<10.0 && ly>=0.0 && ly<16.0){\n"
    "                float dv = dgt==0 ? floor(mod(fh,1000.0)/100.0)\n"
    "                         : dgt==1 ? floor(mod(fh,100.0)/10.0)\n"
    "                         : floor(mod(fh,10.0));\n"
    "                float code = seg_code(dv);\n"
    "                float in_h=(lx>=2.0&&lx<8.0)?1.0:0.0;\n"
    "                float in_l=(lx<2.0||lx>=8.0)?1.0:0.0;\n"
    "                float in_u=(ly>=8.0&&ly<14.0)?1.0:0.0;\n"
    "                float in_lo=(ly>=2.0&&ly<8.0)?1.0:0.0;\n"
    "                float sa=in_h*(ly>=14.0?1.0:0.0);\n"
    "                float sd=in_h*(ly<2.0?1.0:0.0);\n"
    "                float sg=in_h*(ly>=7.0&&ly<9.0?1.0:0.0);\n"
    "                float sf=in_l*(lx<2.0?1.0:0.0)*in_u;\n"
    "                float sb=in_l*(lx>=8.0?1.0:0.0)*in_u;\n"
    "                float se=in_l*(lx<2.0?1.0:0.0)*in_lo;\n"
    "                float sc=in_l*(lx>=8.0?1.0:0.0)*in_lo;\n"
    "                float lit = sa*mod(code,2.0) + sb*mod(floor(code/2.0),2.0)\n"
    "                          + sc*mod(floor(code/4.0),2.0) + sd*mod(floor(code/8.0),2.0)\n"
    "                          + se*mod(floor(code/16.0),2.0) + sf*mod(floor(code/32.0),2.0)\n"
    "                          + sg*mod(floor(code/64.0),2.0);\n"
    "                if (lit > 0.5) { gl_FragColor = vec4(0.2,1.0,0.35,1.0); return; }\n"
    "            }\n"
    "        }\n"
    "    }\n"
    /* resolution text region: right of FPS digits, top 26px.
       NOTE: this EGL displays textures rotated 180 - sample (1-u,1-v). */
    "    if (fc.x < 200.0 && fc.y > u_res.y - 26.0) {\n"
    "        float rx = (fc.x - 56.0) / 144.0;\n"
    "        float ry = (fc.y - (u_res.y - 24.0)) / 16.0;\n"
    "        if (rx>=0.0 && rx<=1.0 && ry>=0.0 && ry<=1.0) {\n"
    "            vec4 t = texture2D(u_resTex, vec2(rx, 1.0-ry));\n"
    "            if (t.a > 0.05) { gl_FragColor = vec4(t.rgb, 0.9); return; }\n"
    "        }\n"
    "    }\n"
    /* center panel region: blend panel texel over the rainbow */
    "    float pw = 512.0, ph = 160.0;\n"
    "    float px = (u_res.x - pw) * 0.5;\n"
    "    float py = (u_res.y - ph) * 0.5;\n"
    "    if (fc.x >= px && fc.x < px+pw && fc.y >= py && fc.y < py+ph) {\n"
    "        float hue2 = mod(fc.x*0.25 - u_time*80.0, 360.0);\n"
    "        vec3 rgb2 = hsv2rgb(hue2);\n"
    "        vec4 t = texture2D(u_panelTex, vec2((fc.x-px)/pw, 1.0-(fc.y-py)/ph));\n"
    "        vec3 outrgb = mix(rgb2, t.rgb, t.a);\n"
    "        float outa = mix(0.42, 0.95, t.a);\n"
    "        gl_FragColor = vec4(outrgb, outa);\n"
    "        return;\n"
    "    }\n"
    /* procedural scrolling rainbow, no u_res dependency */
    "    float hue = mod(fc.x*0.25 - u_time*80.0, 360.0);\n"
    "    vec3 rgb = hsv2rgb(hue);\n"
    "    gl_FragColor = vec4(rgb, 0.42);\n"
    "}\n";

/* quad program: textured rectangle in pixel coords (origin top-left) */
static const char *VSQ =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "uniform vec2 u_res;\n"
    "varying vec2 v_uv;\n"
    "void main(){\n"
    "    v_uv = a_uv;\n"
    "    gl_Position = vec4(a_pos.x/u_res.x*2.0-1.0, 1.0-a_pos.y/u_res.y*2.0, 0.0, 1.0);\n"
    "}\n";
static const char *FSQ =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "void main(){ gl_FragColor = texture2D(u_tex, v_uv); }\n";

static GLuint mkshader(GLenum type,const char*src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char l[512];glGetShaderInfoLog(s,512,NULL,l);fprintf(stderr,"shader: %s\n",l);}
    return s;
}
static GLuint mkprog(const char*vs,const char*fs){
    GLuint p=glCreateProgram();
    glAttachShader(p,mkshader(GL_VERTEX_SHADER,vs));
    glAttachShader(p,mkshader(GL_FRAGMENT_SHADER,fs));
    glLinkProgram(p);
    GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){char l[512];glGetProgramInfoLog(p,512,NULL,l);fprintf(stderr,"link: %s\n",l);}
    return p;
}

/* build the center panel bitmap for a keycode; returns nothing, fills Bmp */
static void build_panel(Bmp*bmp,int keycode){
    memset(bmp->px,0,(size_t)bmp->w*bmp->h*4);
    const KeyEnt*e=key_find(keycode);
    const char*name=e?e->name:(keycode>=0?"?":"REMOTE READY");
    int icon_id=e?e->icon:(keycode>=0?IC_KEY:IC_OK);
    u32 col=e?e->color:(keycode>=0?0xffffffff:0xff40ff70);
    char sub[64];
    if(e&&e->sub)snprintf(sub,sizeof sub,"KEY %d  -  %s",keycode,e->sub);
    else if(keycode>=0)snprintf(sub,sizeof sub,"KEY %d",keycode);
    else snprintf(sub,sizeof sub,"waiting for remote input");
    /* panel background: rounded-ish dark box + accent border */
    bmp_fillrect(bmp,6,6,bmp->w-12,bmp->h-12,0x90080810);
    bmp_rect(bmp,6,6,bmp->w-13,bmp->h-13,col);
    /* icon on the left, 56x56 */
    Bmp ic;bmp_init(&ic,56,56);
    icon_draw(&ic,icon_id,col,e?e->sub:NULL);
    for(int y=0;y<56;y++)for(int x=0;x<56;x++){
        u32 c=ic.px[y*56+x];
        if((c>>24)&255)bmp_put(bmp,20+x,52+y,c);
    }
    bmp_free(&ic);
    /* name (scale 3) + sub (scale 2), left of icon end */
    int tx=92;
    bmp_text(bmp,tx,44,name,3,0xffffffff);
    bmp_text(bmp,tx,96,sub,2,0x80ffffff);
    /* right side: big keycode */
    char kc[16];snprintf(kc,sizeof kc,"#%d",keycode);
    int kw=bmp_text_w(kc,3);
    bmp_text(bmp,bmp->w-kw-20,44,kc,3,col);
}

/* build resolution label bitmap "1280x720" (scale 2) */
static void build_reslabel(Bmp*bmp,const char*txt){
    memset(bmp->px,0,(size_t)bmp->w*bmp->h*4);
    bmp_text(bmp,0,0,txt,2,0xff40ff70);
}

static void tex_upload(GLuint tex,Bmp*b){
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,b->w,b->h,0,GL_RGBA,GL_UNSIGNED_BYTE,b->px);
}

int main(int argc,char**argv){
#ifdef PSO_PATTERN
    signal(SIGTERM,pattern_stop);
    signal(SIGINT,pattern_stop);
#endif
    int secs=0,width=0,dlid=DLID_PRIMARY,info=0;
    int parity=-1,buffermode=-1,coop=DLSCL_SHARED;
    int have_parity=0,have_bm=0;
    const char*keyfile="/tmp/irserv_key";

    if(argc==1){usage(stderr,argv[0]);return 1;}

    int optmode=0;
    for(int i=1;i<argc;i++){
        const char*a=argv[i];
        if(a[0]!='-')continue;
        if(!strncmp(a,"--dfb",5))continue;
        optmode=1;break;
    }
    if(optmode){
        static const struct option lo[]={
            {"time",1,0,'t'},{"width",1,0,'w'},{"dlid",1,0,'d'},
            {"info",0,0,'i'},{"parity",1,0,'p'},{"buffermode",1,0,'b'},
            {"coop",1,0,'c'},{"keyfile",1,0,'k'},{"help",0,0,'h'},{0,0,0,0}};
        opterr=0;
        int c;
        while((c=getopt_long(argc,argv,"ht:w:d:ip:b:c:k:",lo,NULL))!=-1){
            switch(c){
            case 'h':usage(stdout,argv[0]);return 0;
            case 't':secs=atoi(optarg);break;
            case 'w':width=atoi(optarg);break;
            case 'd':dlid=atoi(optarg);break;
            case 'i':info=1;break;
            case 'p':parity=atoi(optarg);have_parity=1;break;
            case 'b':buffermode=atoi(optarg);have_bm=1;break;
            case 'c':coop=atoi(optarg);break;
            case 'k':keyfile=optarg;break;
            default:
                if(optopt)fprintf(stderr,"unknown option -%c\n",optopt);
                else fprintf(stderr,"unknown option %s\n",argv[optind-1]);
                usage(stderr,argv[0]);return 1;
            }
        }
        if(optind<argc){
            fprintf(stderr,"unexpected argument: %s\n",argv[optind]);
            usage(stderr,argv[0]);return 1;
        }
    }else{
        secs=atoi(argv[1]);
        width=argc>2?atoi(argv[2]):0;
        dlid=argc>3?atoi(argv[3]):DLID_PRIMARY;
        info=argc>4?1:0;
        if(argc>5){parity=atoi(argv[5]);have_parity=1;}
        if(argc>6){buffermode=atoi(argv[6]);have_bm=1;}
        coop=argc>7?atoi(argv[7]):DLSCL_SHARED;
    }

    DFBResult ret;
    IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;

    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"dfb init: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"dfb create: %s\n",DirectFBErrorString(ret));return 1;}
    if(dlid<0){
        for(int i=0;i<16;i++){
            IDirectFBDisplayLayer *l=NULL;
            if(dfb->GetDisplayLayer(dfb,i,&l)!=DFB_OK||!l)break;
                DFBDisplayLayerDescription ld;l->GetDescription(l,&ld);
                fprintf(stderr,"  [%d] type=0x%x caps=0x%x name=%.24s lvl=%d regions=%d sources=%d clip=%d\n",
                    i,ld.type,ld.caps,ld.name,ld.level,ld.regions,ld.sources,ld.clip_regions);
                l->Release(l);
        }
        return 0;
    }
    dfb->GetDisplayLayer(dfb,dlid,&layer);

    DFBDisplayLayerConfig lcfg;layer->GetConfiguration(layer,&lcfg);
    int W=lcfg.width,H=lcfg.height;
    if(have_parity){
        DFBResult fr=layer->SetFieldParity(layer,parity);
        fprintf(stderr,"field_parity=%d -> %s\n",parity,DirectFBErrorString(fr));
    }
    if(have_bm){
        layer->SetCooperativeLevel(layer,DLSCL_ADMINISTRATIVE);
        DFBDisplayLayerConfig nc=lcfg;
        nc.flags=DLCONF_BUFFERMODE;nc.buffermode=buffermode;
        DFBDisplayLayerConfigFlags failed=0;
        DFBResult tr=layer->TestConfiguration(layer,&nc,&failed);
        DFBResult sr=layer->SetConfiguration(layer,&nc);
        fprintf(stderr,"bm=%d test=%s failed=0x%x set=%s\n",
            buffermode,DirectFBErrorString(tr),failed,DirectFBErrorString(sr));
        layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    }
    if(info){
        DFBDisplayLayerDescription ld;layer->GetDescription(layer,&ld);
        fprintf(stderr,"layer type=0x%x caps=0x%x name=%.24s level=%d regions=%d sources=%d clip=%d\n",
            ld.type,ld.caps,ld.name,ld.level,ld.regions,ld.sources,ld.clip_regions);
        fprintf(stderr,"  cfg flags=0x%x %dx%d fmt=%d buf=%d src=%u opts=0x%x caps=0x%x\n",
            lcfg.flags,lcfg.width,lcfg.height,lcfg.pixelformat,lcfg.buffermode,
            lcfg.source,lcfg.options,lcfg.surface_caps);
        int fld=-1;layer->GetCurrentOutputField(layer,&fld);
        fprintf(stderr,"  output_field=%d\n",fld);
        DFBDisplayLayerSourceDescription sd[16];memset(sd,0,sizeof sd);
        if(ld.sources>0&&ld.sources<=16){layer->GetSourceDescriptions(layer,sd);
            for(int i=0;i<ld.sources;i++)fprintf(stderr,"  src[%d] id=%u name=%.24s caps=0x%x\n",
                i,sd[i].source_id,sd[i].name,sd[i].caps);}
    }
    if(width>0){W=width>lcfg.width?lcfg.width:width;H=W*9/16;if(H>lcfg.height)H=lcfg.height;}
    if(coop>=0&&coop<=2){DFBResult cr=layer->SetCooperativeLevel(layer,coop);
        fprintf(stderr,"coop=%d -> %s\n",coop,DirectFBErrorString(cr));}
    DFBWindowDescription d;memset(&d,0,sizeof(d));
    d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    d.width=W;d.height=H;d.pixelformat=DSPF_ARGB;d.posx=0;d.posy=0;
    ret=layer->CreateWindow(layer,&d,&win);
    if(ret){fprintf(stderr,"win: %s\n",DirectFBErrorString(ret));return 1;}
    win->SetOpacity(win,255);
    win->RaiseToTop(win);
    win->GetSurface(win,&surf);
    printf("dfb window %dx%d\n",W,H);fflush(stdout);

    EGLContext ctx=EGL_NO_CONTEXT;
    EGLSurface es=EGL_NO_SURFACE;
    int result=1;
    EGLDisplay dpy=EGL_NO_DISPLAY;int di=-1;
    EGLNativeDisplayType nd[5]={(EGLNativeDisplayType)dfb,(EGLNativeDisplayType)layer,
        (EGLNativeDisplayType)win,(EGLNativeDisplayType)surf,(EGLNativeDisplayType)NULL};
    for(int i=0;i<5&&dpy==EGL_NO_DISPLAY;i++){dpy=eglGetDisplay(nd[i]);if(dpy==EGL_NO_DISPLAY)eglGetError();else di=i;}
    if(dpy==EGL_NO_DISPLAY){fprintf(stderr,"no EGL display\n");goto out;}
    EGLint maj,min;
    if(!eglInitialize(dpy,&maj,&min)){fprintf(stderr,"eglInit err=%x\n",eglGetError());goto out;}
    EGLint cfgAtt[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                     EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig cfg;EGLint ncfg=0;
    if(!eglChooseConfig(dpy,cfgAtt,&cfg,1,&ncfg)||ncfg<1){fprintf(stderr,"cfg err=%x\n",eglGetError());goto out;}
    int si=-1;
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)surf,(EGLNativeWindowType)win,
        (EGLNativeWindowType)dfb,(EGLNativeWindowType)NULL};
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);if(es==EGL_NO_SURFACE)eglGetError();else si=i;}
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
    printf("egl dpy idx=%d win idx=%d\n",di,si);fflush(stdout);
    EGLint ctxAtt[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ctxAtt);
    if(ctx==EGL_NO_CONTEXT){fprintf(stderr,"ctx err=%x\n",eglGetError());goto out;}
    if(!eglMakeCurrent(dpy,es,es,ctx)){fprintf(stderr,"makeCurrent err=%x\n",eglGetError());goto out;}
    printf("GL %s | %s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER));fflush(stdout);

    /* ---- main rainbow+fps program ---- */
    GLuint prog=mkprog(VS,FS);
    glUseProgram(prog);
    GLint u_res=glGetUniformLocation(prog,"u_res");
    GLint u_time=glGetUniformLocation(prog,"u_time");
    glUniform2f(u_res,(float)W,(float)H);
    GLint u_fps=glGetUniformLocation(prog,"u_fps");
    glUniform1f(u_fps,0.0f);
    /* resolution label texture (static) */
    GLuint tex_res=0,tex_panel=0;
    glGenTextures(1,&tex_res);glGenTextures(1,&tex_panel);
    glBindTexture(GL_TEXTURE_2D,tex_res);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    {
        char rl[64];snprintf(rl,sizeof rl,"%dx%d",W,H);
        Bmp rb;bmp_init(&rb,256,24);build_reslabel(&rb,rl);tex_upload(tex_res,&rb);bmp_free(&rb);
    }
    glUniform1i(glGetUniformLocation(prog,"u_resTex"),1);
    glUniform1i(glGetUniformLocation(prog,"u_panelTex"),2);
    /* panel texture starts empty 512x160 */
    {
        Bmp pb;bmp_init(&pb,512,160);build_panel(&pb,-1);tex_upload(tex_panel,&pb);bmp_free(&pb);
    }
    glBindTexture(GL_TEXTURE_2D,tex_panel);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);

    /* ---- textured quad program (unused: we draw panels via main prog) ---- */
    (void)VSQ;(void)FSQ;(void)mkprog;

    static const GLfloat quad[]={-1,-1, 1,-1, -1,1, 1,1};
    GLuint vbo;glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
    int vw=W, vh=H;
    glViewport(0,0,vw,vh);

    /* key polling state */
    int last_key=-2;
    Bmp panel;bmp_init(&panel,512,160);

    struct timeval tv0,tv1,tv2;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,fps_t=t0,fps=0,swap_t=0;long fc=0;int frame=0;
    for(;;){
#ifdef PSO_PATTERN
        if(request_exit)break;
#endif
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        /* poll keyfile every ~150 ms (tmpfs read is cheap) */
        if((frame&7)==0){
            int kc=-1;
            FILE*kf=fopen(keyfile,"r");
            if(kf){if(fscanf(kf,"%d",&kc)!=1)kc=-1;fclose(kf);}
            if(kc>=0 && kc!=last_key){
                last_key=kc;
                build_panel(&panel,kc);
                tex_upload(tex_panel,&panel);
                printf("key -> %d\n",kc);fflush(stdout);
            }
        }
        /* bind textures: unit1=res (static, uploaded once), unit2=panel */
        glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,tex_res);
        glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,tex_panel);
        glActiveTexture(GL_TEXTURE0);
        glUniform1f(u_time,(float)(now-t0));
        glUniform1f(u_fps,(float)fps);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        gettimeofday(&tv2,NULL);
        if(!eglSwapBuffers(dpy,es)){bmp_free(&panel);goto out;}
        struct timeval tv3;gettimeofday(&tv3,NULL);
        swap_t+=(tv3.tv_sec+tv3.tv_usec*1e-6)-(tv2.tv_sec+tv2.tv_usec*1e-6);
        fc++;frame++;
        if(now-fps_t>=1.0){
            fps=fc/(now-fps_t);fc=0;fps_t=now;
            printf("FPS=%.1f swap_ms=%.1f frame=%d\n",fps,swap_t*1000.0/frame,frame);fflush(stdout);
            swap_t=0;
        }
        if(secs>0&&now-t0>=secs)break;
    }
    printf("done %d frames\n",frame);fflush(stdout);
    bmp_free(&panel);
    result=0;
out:
    if(dpy!=EGL_NO_DISPLAY){
        eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(ctx!=EGL_NO_CONTEXT)eglDestroyContext(dpy,ctx);
        if(es!=EGL_NO_SURFACE)eglDestroySurface(dpy,es);
        eglTerminate(dpy);
    }
    if(surf)surf->Release(surf);if(win)win->Release(win);
    if(layer)layer->Release(layer);if(dfb)dfb->Release(dfb);
    return result;
}
