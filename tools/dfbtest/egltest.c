// egltest - minimal EGL/GLES2 on DirectFB PoC for CHiQ U43H7L
// Tries eglGetDisplay(IDirectFB*) then platform display fallback.
// Draws a rotating-color fullscreen quad via GLES2 if EGL comes up.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <stdint.h>
#include <math.h>
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

typedef uint8_t u8; typedef uint32_t u32;
typedef EGLDisplay (EGLAPIENTRYP PFNEGLGETPLATFORMDISPLAYEXTPROC)(EGLenum,EGLNativeDisplayType,const EGLint*);

static const char *egls(EGLint e){return eglQueryString(EGL_NO_DISPLAY,(EGLint)e);}

int main(int argc,char**argv){
    int secs=argc>1?atoi(argv[1]):10;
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
    printf("dfb window %dx%d ok\n",W,H);fflush(stdout);

    /* ---- EGL ---- */
    void *cands_d[]={dfb,layer,win,surf,NULL};
    const char*cn[]={"dfb","layer","win","surf","NULL"};
    EGLDisplay dpy=EGL_NO_DISPLAY;
    for(int i=0;i<5;i++){
        EGLDisplay t=eglGetDisplay((EGLNativeDisplayType)cands_d[i]);
        printf("eglGetDisplay(%s)=%p err=%x\n",cn[i],(void*)t,eglGetError());fflush(stdout);
        if(t!=EGL_NO_DISPLAY){dpy=t;break;}
    }
    if(dpy==EGL_NO_DISPLAY){
        /* try platform display: scan a wider enum range */
        PFNEGLGETPLATFORMDISPLAYEXTPROC gp=(PFNEGLGETPLATFORMDISPLAYEXTPROC)
            eglGetProcAddress("eglGetPlatformDisplayEXT");
        printf("gp=%p\n",(void*)gp);fflush(stdout);
        if(gp){
            for(EGLenum e=0x3000;e<0x3600;e+=4){
                EGLDisplay t=gp(e,(void*)dfb,NULL);
                EGLint err=eglGetError();
                if(t!=EGL_NO_DISPLAY||err!=0x300c){
                    printf("platform 0x%x -> %p err=%x\n",e,(void*)t,err);fflush(stdout);
                    if(t!=EGL_NO_DISPLAY){dpy=t;break;}
                }
            }
        }
    }
    if(dpy==EGL_NO_DISPLAY){fprintf(stderr,"no EGL display\n");goto out;}
    EGLint maj,min;
    if(!eglInitialize(dpy,&maj,&min)){fprintf(stderr,"eglInitialize err=%x\n",eglGetError());goto out;}
    printf("EGL %d.%d vendor=%s version=%s client=%s\n",maj,min,
        eglQueryString(dpy,EGL_VENDOR),eglQueryString(dpy,EGL_VERSION),eglQueryString(dpy,EGL_CLIENT_APIS));fflush(stdout);

    const char*ext=eglQueryString(dpy,EGL_EXTENSIONS);
    printf("ext=%s\n",ext?ext:"(null)");fflush(stdout);
    EGLint cfgAtt[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
                     EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig cfg;EGLint ncfg=0;
    if(!eglChooseConfig(dpy,cfgAtt,&cfg,1,&ncfg)||ncfg<1){
        fprintf(stderr,"chooseConfig err=%x n=%d\n",eglGetError(),ncfg);goto out;}
    printf("cfg ok\n");fflush(stdout);
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)win,(EGLNativeWindowType)surf,(EGLNativeWindowType)dfb,(EGLNativeWindowType)0};
    const char*nn[4]={"win","surf","dfb","NULL"};
    EGLSurface es=EGL_NO_SURFACE;
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){
        es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);
        printf("windowSurface(%s)=%p err=%x\n",nn[i],(void*)es,eglGetError());fflush(stdout);
    }
    if(es==EGL_NO_SURFACE){
        es=eglCreatePixmapSurface(dpy,cfg,(EGLNativePixmapType)surf,NULL);
        printf("pixmapSurface(surf)=%p err=%x\n",(void*)es,eglGetError());fflush(stdout);
    }
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
    printf("surface ok\n");fflush(stdout);
    EGLint ctxAtt[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ctxAtt);
    if(ctx==EGL_NO_CONTEXT){fprintf(stderr,"createContext err=%x\n",eglGetError());goto out;}
    if(!eglMakeCurrent(dpy,es,es,ctx)){fprintf(stderr,"makeCurrent err=%x\n",eglGetError());goto out;}
    printf("GL_VENDOR=%s\nGL_RENDERER=%s\nGL_VERSION=%s\n",
        glGetString(GL_VENDOR),glGetString(GL_RENDERER),glGetString(GL_VERSION));fflush(stdout);

    /* trivial rotating clear-color quad fullscreen */
    const char*vs="attribute vec4 p;void main(){gl_Position=p;}";
    const char*fs="precision mediump float;uniform vec4 c;void main(){gl_FragColor=c;}";
    GLuint vsid=glCreateShader(GL_VERTEX_SHADER);glShaderSource(vsid,1,&vs,NULL);glCompileShader(vsid);
    GLuint fsid=glCreateShader(GL_FRAGMENT_SHADER);glShaderSource(fsid,1,&fs,NULL);glCompileShader(fsid);
    GLuint pr=glCreateProgram();glAttachShader(pr,vsid);glAttachShader(pr,fsid);glLinkProgram(pr);
    GLint cp=glGetUniformLocation(pr,"c");
    glUseProgram(pr);
    GLfloat quad[]={-1,-1,0,1, 1,-1,0,1, -1,1,0,1, 1,1,0,1};
    GLuint vb;glGenBuffers(1,&vb);glBindBuffer(GL_ARRAY_BUFFER,vb);
    glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,0,NULL);
    glViewport(0,0,W,H);
    glDisable(GL_DEPTH_TEST);

    struct timeval tv0,tv1;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,last=t0,fps=0,fps_t=t0;long fc=0;int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        float t=(float)(now-t0);
        glClearColor(0.5f+0.5f*sinf(t),0.5f+0.5f*sinf(t+2.1f),0.5f+0.5f*sinf(t+4.2f),1.0f);
        glUniform4f(cp,0.2f+0.2f*sinf(t*3),0.3f,0.7f,1.0f);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        eglSwapBuffers(dpy,es);
        fc++;if(now-fps_t>=1.0){fps=fc/(now-fps_t);fc=0;fps_t=now;
            printf("FPS=%.1f frame=%d\n",fps,frame);fflush(stdout);}
        frame++;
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
