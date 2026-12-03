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
    "precision mediump float;\n"
    "uniform vec2 u_res;\n"
    "uniform float u_time;\n"
    "void main(){ gl_FragColor = vec4(0.5+0.5*sin(u_time),0.3,0.7,0.42); }\n";

static GLuint mkshader(GLenum type,const char*src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char l[512];glGetShaderInfoLog(s,512,NULL,l);fprintf(stderr,"shader: %s\n",l);}
    return s;
}

int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):0;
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

    EGLDisplay dpy=EGL_NO_DISPLAY;
    EGLNativeDisplayType nd[5]={(EGLNativeDisplayType)NULL,(EGLNativeDisplayType)dfb,
        (EGLNativeDisplayType)layer,(EGLNativeDisplayType)win,(EGLNativeDisplayType)surf};
    for(int i=0;i<5&&dpy==EGL_NO_DISPLAY;i++){dpy=eglGetDisplay(nd[i]);if(dpy==EGL_NO_DISPLAY)eglGetError();}
    if(dpy==EGL_NO_DISPLAY){fprintf(stderr,"no EGL display\n");goto out;}
    EGLint maj,min;
    if(!eglInitialize(dpy,&maj,&min)){fprintf(stderr,"eglInit err=%x\n",eglGetError());goto out;}
    EGLint cfgAtt[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                     EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig cfg;EGLint ncfg=0;
    if(!eglChooseConfig(dpy,cfgAtt,&cfg,1,&ncfg)||ncfg<1){fprintf(stderr,"cfg err=%x\n",eglGetError());goto out;}
    EGLSurface es=EGL_NO_SURFACE;
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)surf,(EGLNativeWindowType)win,
        (EGLNativeWindowType)dfb,(EGLNativeWindowType)NULL};
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);if(es==EGL_NO_SURFACE)eglGetError();}
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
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

    static const GLfloat quad[]={-1,-1, 1,-1, -1,1, 1,1};
    GLuint vbo;glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
    glViewport(0,0,W,H);

    struct timeval tv0,tv1;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,fps_t=t0,fps=0;long fc=0;int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        glUniform1f(u_time,(float)(now-t0));
        glUniform1f(u_fps,(float)fps);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        eglSwapBuffers(dpy,es);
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
