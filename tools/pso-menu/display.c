#include "display.h"
#ifdef PSO_TV
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdio.h>

static IDirectFB *dfb;
static IDirectFBDisplayLayer *layer;
static IDirectFBWindow *window;
static IDirectFBSurface *surface;
static EGLDisplay display=EGL_NO_DISPLAY;
static EGLSurface target=EGL_NO_SURFACE;
static EGLContext context=EGL_NO_CONTEXT;
static GLuint texture,program;
static int display_w,display_h;
static const GLfloat quad[]={-1,-1,1,-1,-1,1,1,1};

static bool shader(GLenum type,const char *src) {
    GLuint id=glCreateShader(type);
    glShaderSource(id,1,&src,NULL);
    glCompileShader(id);
    GLint ok=0;
    glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if (ok) glAttachShader(program,id);
    else {
        char log[512]={0};
        glGetShaderInfoLog(id,sizeof log,NULL,log);
        fprintf(stderr,"Shader compile: %s\n",log);
    }
    glDeleteShader(id);
    return ok!=0;
}

bool display_open(int width,int height,int layer_index) {
    DFBDisplayLayerConfig info;
    if (DirectFBInit(NULL,NULL) || DirectFBCreate(&dfb) ||
        dfb->GetDisplayLayer(dfb,layer_index,&layer) ||
        layer->SetCooperativeLevel(layer,DLSCL_SHARED) ||
        layer->GetConfiguration(layer,&info) || info.width<=0 || info.height<=0)
        return false;
    fprintf(stderr,"PSO canvas %dx%d, DirectFB layer %dx%d\n",width,height,info.width,info.height);
    DFBWindowDescription w={
        .flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY,
        .caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS,
        .width=info.width,.height=info.height,.pixelformat=DSPF_ARGB
    };
    if (layer->CreateWindow(layer,&w,&window) || window->GetSurface(window,&surface)) return false;
    display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig config;
    EGLint n;
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint es2[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    if (!eglInitialize(display,NULL,NULL) || !eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(display,attrs,&config,1,&n) || !n) return false;
    target=eglCreateWindowSurface(display,config,(EGLNativeWindowType)surface,NULL);
    context=eglCreateContext(display,config,EGL_NO_CONTEXT,es2);
    if (target==EGL_NO_SURFACE || context==EGL_NO_CONTEXT ||
        !eglMakeCurrent(display,target,target,context)) return false;
    program=glCreateProgram();
    if (!shader(GL_VERTEX_SHADER,
        "attribute vec2 xy; varying vec2 uv; void main(){gl_Position=vec4(xy,0.,1.);"
        "uv=vec2(.5+.5*xy.x,.5-.5*xy.y);}") ||
        !shader(GL_FRAGMENT_SHADER,
        "precision mediump float; varying vec2 uv; uniform sampler2D ui;"
        "uniform float scan,vig,lines,curve,fringe;"
        "vec2 warp(vec2 uv){vec2 d=uv-vec2(0.5);return vec2(0.5)+d*(1.0+curve*dot(d,d));}"
        "void main(){vec2 d=uv-vec2(0.5);"
        "float r2=dot(d,d);"
        "vec2 w=warp(uv);"
        "float ca=fringe*r2;"
        "vec4 c;"
        "c.r=texture2D(ui,w+vec2(ca,0.)).r;"
        "vec4 g=texture2D(ui,w);"
        "c.g=g.g; c.a=g.a;"
        "c.b=texture2D(ui,w-vec2(ca,0.)).b;"
        "float s=1.0-scan*0.5*(0.5+0.5*sin(uv.y*lines*6.2831853));"
        "c.rgb*=s*(1.0-vig*r2*1.6);"
        "gl_FragColor=c;}")) return false;
    glBindAttribLocation(program,0,"xy");
    glLinkProgram(program);
    GLint linked;
    glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if (!linked) return false;
    display_w=info.width;display_h=info.height;
    glUseProgram(program);
    glViewport(0,0,info.width,info.height);
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    return glGetError()==GL_NO_ERROR && !window->RaiseToTop(window);
}

void display_effects(float scan,float vig,float lines,float curve,float fringe) {
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"scan"),scan);
        glUniform1f(glGetUniformLocation(program,"vig"),vig);
        glUniform1f(glGetUniformLocation(program,"lines"),lines);
        glUniform1f(glGetUniformLocation(program,"curve"),curve);
        glUniform1f(glGetUniformLocation(program,"fringe"),fringe);
    }
}

bool display_frame(SDL_Surface *s) {
    static bool visible;
    if (s->pitch!=s->w*4) return false;
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,s->w,s->h,GL_RGBA,GL_UNSIGNED_BYTE,s->pixels);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (glGetError()!=GL_NO_ERROR || !eglSwapBuffers(display,target)) return false;
    if (!visible) visible=window->SetOpacity(window,255)==DFB_OK;
    return visible;
}

bool display_frame_gl(unsigned int src) {
    static bool visible;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,display_w,display_h);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,src);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (glGetError()!=GL_NO_ERROR || !eglSwapBuffers(display,target)) return false;
    if (!visible) visible=window->SetOpacity(window,255)==DFB_OK;
    return visible;
}

bool display_close(void) {
    bool ok=true;
    if (display!=EGL_NO_DISPLAY) {
        if (context!=EGL_NO_CONTEXT && eglGetCurrentContext()==context) {
            glDeleteTextures(1,&texture);
            if (program) glDeleteProgram(program);
            glFinish();
            ok &= eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        }
        if (context!=EGL_NO_CONTEXT) ok &= eglDestroyContext(display,context);
        if (target!=EGL_NO_SURFACE) ok &= eglDestroySurface(display,target);
        ok &= eglTerminate(display);
    }
    if (surface) ok &= !surface->Release(surface);
    if (window) ok &= !window->Release(window);
    if (layer) ok &= !layer->Release(layer);
    if (dfb) ok &= !dfb->Release(dfb);
    return ok;
}
#else
static SDL_Window *window;
bool display_open(int width,int height,int layer_index) {
    (void)layer_index;
    window=SDL_CreateWindow("PSO TV",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,width,height,0);
    return window!=NULL;
}
void display_effects(float scan,float vig,float lines,float curve,float fringe) {
    (void)scan;(void)vig;(void)lines;(void)curve;(void)fringe;
}
bool display_frame(SDL_Surface *s) {
    (void)s;
    return false;
}
bool display_frame_gl(unsigned int tex) {
    (void)tex;
    return false;
}
bool display_close(void) {
    SDL_DestroyWindow(window);
    return true;
}
#endif
