// dfbegl2 - minimal GPU test for CHiQ U43H7L (soft-float/softfp build)
// Fullscreen translucent rainbow that scrolls horizontally, GPU only.
// Small readable FPS counter top-left (OSD texture, correct orientation).
// Usage: dfbegl2 [seconds]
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


typedef uint8_t u8; typedef uint32_t u32;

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
    "uniform sampler2D u_rain;\n"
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
    /* scrolling rainbow via 256x1 LUT texture */
    "    gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0);\n"
    "}\n";

static GLuint mkshader(GLenum type,const char*src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char l[512];glGetShaderInfoLog(s,512,NULL,l);fprintf(stderr,"shader: %s\n",l);}
    return s;
}

static void *read_global_dfb_handle(void){
    /* libMali.so keeps its own IDirectFB* in global_dfb_handle @ vaddr 0x179d38.
       Find the library load base via /proc/self/maps and read the pointer. */
    FILE *f=fopen("/proc/self/maps","r");
    if(!f)return NULL;
    char line[512];unsigned long base=0;
    while(fgets(line,sizeof line,f)){
        if(strstr(line,"libMali.so")&&strstr(line,"r-xp")){
            base=strtoul(line,NULL,16);break;
        }
    }
    fclose(f);
    /* the r-xp segment is not necessarily the first mapping; scan for the
       lowest mapping of libMali.so instead */
    if(!base){
        f=fopen("/proc/self/maps","r");
        unsigned long lo=~0UL;
        while(fgets(line,sizeof line,f)){
            if(strstr(line,"libMali.so")){
                unsigned long a=strtoul(line,NULL,16);
                if(a<lo)lo=a;
            }
        }
        fclose(f);
        if(lo!=~0UL)base=lo;
    }
    if(!base)return NULL;
    /* dfb_memory_open: slot_addr = *(base+0x177d94); DirectFBCreate writes
       the IDirectFB* into *slot_addr */
    void *slot=*(void**)(base+0x177da8);
    void *h=slot?*(void**)slot:NULL;
    fprintf(stderr,"libMali base=%lx slot=%p dfb_handle=%p\n",base,slot,h);
    return h;
}

int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):0;
    DFBResult ret;
    IDirectFB *dfb=NULL;IDirectFBDisplayLayer *layer=NULL;
    IDirectFBWindow *win=NULL;IDirectFBSurface *surf=NULL;
    int W=1920,H=1080;

    /* EGL first: libMali's directfb platform creates its own DFB connection */
    EGLDisplay dpy=eglGetDisplay((EGLNativeDisplayType)NULL);
    if(dpy==EGL_NO_DISPLAY){fprintf(stderr,"no EGL display\n");return 1;}
    EGLint maj,min;
    if(!eglInitialize(dpy,&maj,&min)){fprintf(stderr,"eglInit err=%x\n",eglGetError());return 1;}
    /* force GPU/memory init: context + makeCurrent without surface may
       trigger _mali_base_common_mem_open -> dfb_memory_open */
    {
        EGLint cfgAtt0[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_NONE};
        EGLConfig c0;EGLint n0=0;
        if(eglChooseConfig(dpy,cfgAtt0,&c0,1,&n0)&&n0>0){
            EGLContext c0x=eglCreateContext(dpy,c0,EGL_NO_CONTEXT,(EGLint[]){EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE});
            if(c0x!=EGL_NO_CONTEXT){
                eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,c0x);
                eglDestroyContext(dpy,c0x);
            }
        }
    }
    /* give the platform a moment, then grab its dfb handle */
    usleep(100000);
    dfb=(IDirectFB*)read_global_dfb_handle();

    /* DirectFBInit already ran inside libMali's platform init - do NOT
       call it again (double init crashes). */
    if(dfb){
        fprintf(stderr,"dfb=%p\n",dfb);fflush(stderr);
        void *vt=*(void**)dfb;
        fprintf(stderr,"dfb=%p vtbl=%p\n",dfb,vt);fflush(stderr);
        int dlid=argc>3?atoi(argv[3]):DLID_PRIMARY;
        ret=dfb->GetDisplayLayer(dfb,dlid,&layer);
        fprintf(stderr,"GetDisplayLayer ret=%d layer=%p\n",ret,layer);fflush(stderr);
        if(ret||!layer){fprintf(stderr,"layer %d: %s\n",dlid,DirectFBErrorString(ret));dfb=NULL;layer=NULL;}
    }
    if(layer){
        DFBDisplayLayerConfig lcfg;layer->GetConfiguration(layer,&lcfg);
        W=lcfg.width;H=lcfg.height;
        layer->SetCooperativeLevel(layer,DLSCL_SHARED);
        DFBWindowDescription d;memset(&d,0,sizeof(d));
        d.flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY;
        d.caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS;
        d.width=W;d.height=H;d.pixelformat=DSPF_ARGB;d.posx=0;d.posy=0;
        ret=layer->CreateWindow(layer,&d,&win);
        if(ret){fprintf(stderr,"win: %s\n",DirectFBErrorString(ret));goto out;}
        win->SetOpacity(win,255);
        win->RaiseToTop(win);
        win->SetStackingClass(win,DWSC_UPPER);
        win->GetSurface(win,&surf);
        printf("dfb window %dx%d (egl-owned dfb)\n",W,H);fflush(stdout);
    }else{
        printf("no dfb window, egl-only %dx%d\n",W,H);fflush(stdout);
    }
    EGLint cfgAtt[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                     EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig cfg;EGLint ncfg=0;
    if(!eglChooseConfig(dpy,cfgAtt,&cfg,1,&ncfg)||ncfg<1){fprintf(stderr,"cfg err=%x\n",eglGetError());goto out;}
    EGLSurface es=EGL_NO_SURFACE;int si=-1;
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)surf,(EGLNativeWindowType)win,
        (EGLNativeWindowType)dfb,(EGLNativeWindowType)NULL};
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);if(es==EGL_NO_SURFACE)eglGetError();else si=i;}
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
    printf("egl win idx=%d\n",si);fflush(stdout);
    EGLint ctxAtt[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ctxAtt);
    if(ctx==EGL_NO_CONTEXT){fprintf(stderr,"ctx err=%x\n",eglGetError());goto out;}
    if(!eglMakeCurrent(dpy,es,es,ctx)){fprintf(stderr,"makeCurrent err=%x\n",eglGetError());goto out;}
    eglSwapInterval(dpy,0); /* try to uncap from compositor vsync */
    printf("GL %s | %s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER));fflush(stdout);

    GLuint vs=mkshader(GL_VERTEX_SHADER,VS), fs=mkshader(GL_FRAGMENT_SHADER,FS);
    GLuint prog=glCreateProgram();glAttachShader(prog,vs);glAttachShader(prog,fs);glLinkProgram(prog);
    GLint pok;glGetProgramiv(prog,GL_LINK_STATUS,&pok);
    if(!pok){char l[512];glGetProgramInfoLog(prog,512,NULL,l);fprintf(stderr,"link: %s\n",l);goto out;}
    glUseProgram(prog);
    GLint u_res=glGetUniformLocation(prog,"u_res");
    GLint u_time=glGetUniformLocation(prog,"u_time");
    glUniform2f(u_res,(float)W,(float)H);
    GLint u_fps=glGetUniformLocation(prog,"u_fps");
    glUniform1f(u_fps,0.0f);
    glUniform1i(glGetUniformLocation(prog,"u_rain"),0);
    /* 256x1 rainbow LUT, computed once on CPU */
    {
        u8 lut[256*3];
        for(int i=0;i<256;i++){
            float h=i*360.0f/256.0f;
            float c=1.0f,x=c*(1.0f-fabsf(fmodf(h/60.0f,2.0f)-1.0f));
            float r,g,b;
            if(h<60){r=c;g=x;b=0;}else if(h<120){r=x;g=c;b=0;}
            else if(h<180){r=0;g=c;b=x;}else if(h<240){r=0;g=x;b=c;}
            else if(h<300){r=x;g=0;b=c;}else{r=c;g=0;b=x;}
            lut[i*3]=(u8)(r*255);lut[i*3+1]=(u8)(g*255);lut[i*3+2]=(u8)(b*255);
        }
        GLuint rt;glGenTextures(1,&rt);glBindTexture(GL_TEXTURE_2D,rt);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGB,256,1,0,GL_RGB,GL_UNSIGNED_BYTE,lut);
    }

    static const GLfloat quad[]={-1,-1, 1,-1, -1,1, 1,1};
    GLuint vbo;glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
    int vw=W, vh=H;
    if(argc>2){ vw=atoi(argv[2]); vh=vw*9/16; if(vh>H)vh=H; }
    glViewport(0,0,vw,vh);

    struct timeval tv0,tv1;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,fps_t=t0,fps=0;long fc=0;int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        glUniform1f(u_time,(float)(now-t0));
        glUniform1f(u_fps,(float)fps);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        eglSwapBuffers(dpy,es);
        if(surf)surf->Flip(surf,(DFBRegion*)0,DSFLIP_WAITFORSYNC);
        if(win&&(frame%5)==0)win->RaiseToTop(win);
        fc++;frame++;
        if(now-fps_t>=1.0){
            fps=fc/(now-fps_t);fc=0;fps_t=now;
            printf("FPS=%.1f frame=%d\n",fps,frame);fflush(stdout);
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
