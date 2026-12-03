// dfbegl - GPU (Mali-470 GLES2) rotating-line pattern for CHiQ U43H7L
// CPU runs the rotating_line engine once per frame (make_frame +
// parametric_prepare) and bakes the crossing table into a 672x320
// RGBA texture; the fragment shader does the per-pixel classification
// (same math as proto_parametric_side) at full 1920x1080.
// Metroidvania split config: METROID_HORIZONTAL + FERMAT_HORIZONTAL.
// One side OPAQUE rainbow, other TRANSLUCENT. FPS counter top-left.
// Usage: dfbegl [seconds] [yflip]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <math.h>
#include <stdint.h>
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include "rotating_line/curve.h"
#include "font8x8_basic.h"

typedef uint8_t u8; typedef uint32_t u32;
typedef EGLDisplay (EGLAPIENTRYP PFNEGLGETPLATFORMDISPLAYEXTPROC)(EGLenum,EGLNativeDisplayType,const EGLint*);

#define CTEX_W 672
#define CTEX_H 320
#define OSD_W 256
#define OSD_H 32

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
    "uniform float u_cos, u_sin, u_flip;\n"
    "uniform sampler2D u_cross;\n"
    "uniform sampler2D u_osd;\n"
    "vec3 hsv2rgb(float h){\n"
    "    float c=1.0, x=c*(1.0-abs(mod(h/60.0,2.0)-1.0));\n"
    "    vec3 rgb = h<60.0?vec3(c,x,0.0):h<120.0?vec3(x,c,0.0):\n"
    "               h<180.0?vec3(0.0,c,x):h<240.0?vec3(0.0,x,c):\n"
    "               h<300.0?vec3(x,0.0,c):vec3(c,0.0,x);\n"
    "    return rgb;\n"
    "}\n"
    "void main(){\n"
    "    vec2 fc = gl_FragCoord.xy;\n"
    /* OSD: top-left 256x32 screen pixels (gl_FragCoord y is bottom-up) */
    "    if (fc.x < 256.0 && fc.y > u_res.y - 32.0) {\n"
    "        vec2 ouv = vec2(fc.x/256.0, (fc.y-(u_res.y-32.0))/32.0);\n"
    "        gl_FragColor = texture2D(u_osd, ouv);\n"
    "        return;\n"
    "    }\n"
    /* proto coords: same mapping as dfbanim (px -> proto) */
    "    float px = fc.x * 240.0 / u_res.x;\n"
    "    float py = (u_flip > 0.5 ? (u_res.y - fc.y) : fc.y) * 160.0 / u_res.y;\n"
    "    float dx = px - 120.0, dy = py - 80.0;\n"
    "    float tangent = dx*u_cos + dy*u_sin;\n"
    "    float normal  = -dx*u_sin + dy*u_cos;\n"
    /* same column/row mapping as proto_parametric_side / bake */
    "    float colf = floor((tangent + 168.0)/0.5);\n"
    "    colf = clamp(colf, 0.0, 671.0);\n"
    "    float rowf = floor(normal + 160.0);\n"
    "    rowf = clamp(rowf, 0.0, 319.0);\n"
    "    vec2 uv = vec2((colf+0.5)/672.0, (rowf+0.5)/320.0);\n"
    "    vec4 t = texture2D(u_cross, uv);\n"
    "    float hue = fc.x * 360.0 / u_res.x;\n"
    "    vec3 rgb = hsv2rgb(hue);\n"
    /* parity odd -> opaque side, even -> translucent (same as dfbanim) */
    "    float a = (t.r > 0.5) ? 1.0 : (110.0/255.0);\n"
    /* divider line: t.g = min distance to a crossing, *2, 0..255 */
    "    float dist = t.g * 127.5;\n"
    "    if (dist < 1.5) rgb = vec3(1.0);\n"
    "    gl_FragColor = vec4(rgb, a);\n"
    "}\n";

static ProtoConfig g_cfg;
static ProtoAnimation g_anim;
static ProtoFrame g_frame;
static u8 g_ctex[CTEX_W*CTEX_H*4];
static u8 g_osd[OSD_W*OSD_H*4];
static char g_osd_str[32] = "";

static GLuint prog, u_cross_tex, u_osd_tex, vbo;
static GLint u_res_l, u_cos_l, u_sin_l, u_flip_l;

static void bake_cross(void){
    for(int c=0;c<CTEX_W;c++){
        int n=g_frame.cross_count[c];
        const float *ys=g_frame.cross_y[c];
        int ptr=0; float prev=-1.0e9f;
        for(int r=0;r<CTEX_H;r++){
            float ny=-160.0f+(float)r+0.5f;
            while(ptr<n && ys[ptr]<=ny){prev=ys[ptr];ptr++;}
            float next=(ptr<n)?ys[ptr]:1.0e9f;
            int parity=ptr&1;
            float d1=ny-prev, d2=next-ny;
            float dist=(d1<d2?d1:d2);
            if(dist>1.0e8f) dist=0.0f;
            u8 *px=g_ctex+((size_t)r*CTEX_W+c)*4;
            px[0]=parity?255:0;
            float g=dist*2.0f; px[1]=g>255.0f?255:(u8)g;
            px[2]=255; px[3]=255;
        }
    }
}

static void osd_putc(u8 *buf,int x,int y,int sc,unsigned char c,u8 r,u8 g,u8 b,u8 a){
    if(c>=128)return;
    for(int gy=0;gy<8;gy++){
        unsigned char row=(unsigned char)font8x8_basic[c][gy];
        for(int gx=0;gx<8;gx++) if(row&(0x80>>gx)){
            for(int sy=0;sy<sc;sy++)for(int sx=0;sx<sc;sx++){
                int px2=x+(gx*sc+sx), py2=y+(gy*sc+sy);
                if(px2<0||px2>=OSD_W||py2<0||py2>=OSD_H)continue;
                u8 *p=buf+((size_t)py2*OSD_W+px2)*4;
                p[0]=r;p[1]=g;p[2]=b;p[3]=a;
            }
        }
    }
}
static void osd_text(const char*t){
    memset(g_osd,0,sizeof g_osd);
    /* translucent dark background over whole OSD rect */
    for(size_t i=3;i<sizeof g_osd;i+=4) g_osd[i]=140;
    int x=10,y=4,sc=3;
    for(const char*p=t;*p;p++){osd_putc(g_osd,x,y,sc,(unsigned char)*p,0,255,0,255);x+=9*sc;}
}

static GLuint mkshader(GLenum type,const char*src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char l[512];glGetShaderInfoLog(s,512,NULL,l);fprintf(stderr,"shader: %s\n",l);}
    return s;
}

static void enable_ftz(void){
#ifdef __arm__
    unsigned int fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u<<24); /* FZ: flush denormals to zero */
    __asm__ volatile("vmsr fpscr, %0" :: "r"(fpscr));
#endif
}

int main(int argc,char**argv){
    enable_ftz();
    int secs=argc>1?atoi(argv[1]):0;
    float yflip=argc>2?atof(argv[2]):0.0f;
    DFBResult ret;
    IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;

    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"dfb init: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"dfb create: %s\n",DirectFBErrorString(ret));return 1;}
    dfb->GetDisplayLayer(dfb,DLID_PRIMARY,&layer);
    DFBDisplayLayerConfig lcfg;layer->GetConfiguration(layer,&lcfg);
    int W=lcfg.width,H=lcfg.height;
    layer->SetCooperativeLevel(layer,DLSCL_SHARED);
    DFBWindowDescription d;memset(&d,0,sizeof(d));
    d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
    d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
    d.width=W;d.height=H;d.pixelformat=DSPF_ARGB;d.posx=0;d.posy=0;
    ret=layer->CreateWindow(layer,&d,&win);
    if(ret){fprintf(stderr,"win: %s\n",DirectFBErrorString(ret));return 1;}
    win->SetOpacity(win,255);
    win->GetSurface(win,&surf);
    printf("dfb window %dx%d\n",W,H);fflush(stdout);

    /* ---- EGL ---- */
    EGLDisplay dpy=EGL_NO_DISPLAY;
    EGLNativeDisplayType nd[5]={(EGLNativeDisplayType)NULL,(EGLNativeDisplayType)dfb,
        (EGLNativeDisplayType)layer,(EGLNativeDisplayType)win,(EGLNativeDisplayType)surf};
    for(int i=0;i<5&&dpy==EGL_NO_DISPLAY;i++){
        dpy=eglGetDisplay(nd[i]);
        if(dpy==EGL_NO_DISPLAY)eglGetError();
    }
    if(dpy==EGL_NO_DISPLAY){fprintf(stderr,"no EGL display\n");goto out;}
    EGLint maj,min;
    if(!eglInitialize(dpy,&maj,&min)){fprintf(stderr,"eglInit err=%x\n",eglGetError());goto out;}
    printf("EGL %d.%d %s / %s\n",maj,min,eglQueryString(dpy,EGL_VENDOR),eglQueryString(dpy,EGL_VERSION));fflush(stdout);
    EGLint cfgAtt[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                     EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
                     EGL_NONE};
    EGLConfig cfg;EGLint ncfg=0;
    if(!eglChooseConfig(dpy,cfgAtt,&cfg,1,&ncfg)||ncfg<1){
        fprintf(stderr,"chooseConfig err=%x n=%d\n",eglGetError(),ncfg);goto out;}
    EGLSurface es=EGL_NO_SURFACE;
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)surf,(EGLNativeWindowType)win,
        (EGLNativeWindowType)dfb,(EGLNativeWindowType)NULL};
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){
        es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);
        if(es==EGL_NO_SURFACE)eglGetError();
    }
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
    EGLint ctxAtt[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ctxAtt);
    if(ctx==EGL_NO_CONTEXT){fprintf(stderr,"ctx err=%x\n",eglGetError());goto out;}
    if(!eglMakeCurrent(dpy,es,es,ctx)){fprintf(stderr,"makeCurrent err=%x\n",eglGetError());goto out;}
    printf("GL %s | %s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER));fflush(stdout);
    const char*glext=glGetString(GL_EXTENSIONS);
    printf("has_float_tex=%d\n",glext&&strstr(glext,"texture_float")?1:0);fflush(stdout);

    /* ---- program ---- */
    GLuint vs=mkshader(GL_VERTEX_SHADER,VS), fs=mkshader(GL_FRAGMENT_SHADER,FS);
    prog=glCreateProgram();glAttachShader(prog,vs);glAttachShader(prog,fs);glLinkProgram(prog);
    GLint pok;glGetProgramiv(prog,GL_LINK_STATUS,&pok);
    if(!pok){char l[512];glGetProgramInfoLog(prog,512,NULL,l);fprintf(stderr,"link: %s\n",l);goto out;}
    glUseProgram(prog);
    u_res_l=glGetUniformLocation(prog,"u_res");
    u_cos_l=glGetUniformLocation(prog,"u_cos");
    u_sin_l=glGetUniformLocation(prog,"u_sin");
    u_flip_l=glGetUniformLocation(prog,"u_flip");
    glUniform1i(glGetUniformLocation(prog,"u_cross"),0);
    glUniform1i(glGetUniformLocation(prog,"u_osd"),1);
    glUniform2f(u_res_l,(float)W,(float)H);
    glUniform1f(u_flip_l,yflip);

    /* fullscreen quad */
    static const GLfloat quad[]={-1,-1, 1,-1, -1,1, 1,1};
    glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
    glViewport(0,0,W,H);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    /* crossing texture 672x320 RGBA8, NEAREST */
    glGenTextures(1,&u_cross_tex);glBindTexture(GL_TEXTURE_2D,u_cross_tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,CTEX_W,CTEX_H,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);

    /* OSD texture 256x32 */
    glGenTextures(1,&u_osd_tex);glBindTexture(GL_TEXTURE_2D,u_osd_tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    osd_text("FPS:---");
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,OSD_W,OSD_H,0,GL_RGBA,GL_UNSIGNED_BYTE,g_osd);
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,u_osd_tex);
    glActiveTexture(GL_TEXTURE0);

    /* ---- rotating_line config: metroidvania split ---- */
    proto_config_defaults(&g_cfg);
    g_cfg.section_count=2;
    g_cfg.rotation_speed=10.0f;
    g_cfg.line_width=2.0f;
    g_cfg.show_divider=true;
    g_cfg.sections[0]=(ProtoSection){
        .formula=PROTO_METROID_HORIZONTAL,.amplitude=30.0f,.cycles=8.0f,
        .phase_speed=0.2f,.stagger_delay=0.4f,.repeat_visible=true,.loop=true};
    g_cfg.sections[1]=(ProtoSection){
        .formula=PROTO_FERMAT_HORIZONTAL,.amplitude=15.0f,.cycles=8.0f,
        .phase_speed=0.2f,.stagger_delay=0.4f,.spiral_layout=1,
        .repeat_visible=true,.loop=true};
    proto_animation_init(&g_anim,&g_cfg);
    proto_make_frame(&g_cfg,&g_anim,&g_frame);

    struct timeval tv0,tv1;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,last=t0,fps=0,fps_t=t0;
    long fc=0;int frame=0;double cpu_ms=0;
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        float dt=(float)(now-last);last=now;
        while(dt>0.0f){float c=dt>0.1f?0.1f:dt;proto_animation_tick(&g_anim,&g_cfg,c);dt-=c;}
        struct timeval c0,c1;gettimeofday(&c0,NULL);
        proto_make_frame(&g_cfg,&g_anim,&g_frame);
        gettimeofday(&c1,NULL);
        cpu_ms=(c1.tv_sec-c0.tv_sec)*1000.0+(c1.tv_usec-c0.tv_usec)/1000.0;
        bake_cross();
        glBindTexture(GL_TEXTURE_2D,u_cross_tex);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,CTEX_W,CTEX_H,GL_RGBA,GL_UNSIGNED_BYTE,g_ctex);
        glUniform1f(u_cos_l,g_frame.cos_angle);
        glUniform1f(u_sin_l,g_frame.sin_angle);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        eglSwapBuffers(dpy,es);
        fc++;frame++;
        if(now-fps_t>=1.0){
            fps=fc/(now-fps_t);fc=0;fps_t=now;
            char buf[32];snprintf(buf,32,"FPS:%03d  CPU:%.1fms",(int)fps,cpu_ms);
            if(strcmp(buf,g_osd_str)){strcpy(g_osd_str,buf);osd_text(buf);
                glBindTexture(GL_TEXTURE_2D,u_osd_tex);
                glTexSubImage2D(GL_TEXTURE_2D,0,0,0,OSD_W,OSD_H,GL_RGBA,GL_UNSIGNED_BYTE,g_osd);
            }
            printf("FPS=%.1f cpu=%.1fms frame=%d\n",fps,cpu_ms,frame);fflush(stdout);
        }
        if(secs>0&&now-t0>=secs)break;
    }
    printf("done %d frames\n",frame);fflush(stdout);
    eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroySurface(dpy,es);eglTerminate(dpy);
out:
    if(surf)surf->Release(surf);if(win)win->Release(win);
    if(layer)layer->Release(layer);if(dfb)dfb->Release(dfb);
    return 0;
}
