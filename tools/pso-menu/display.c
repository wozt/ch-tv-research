#include "display.h"
#ifdef PSO_TV
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <math.h>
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

/* Bloom: canvas -> quarter-res brightpass -> H blur -> V blur -> add in
   the composite shader. All passes reuse the same fullscreen quad. */
static GLuint down_prog,blur_prog;
static GLint down_px,blur_dir;
static GLuint bloom_tex[2],bloom_fbo[2];
static int bloom_w,bloom_h;
static float bloom_amt;
static bool bloom_failed;

static bool shader_into(GLuint prog,GLenum type,const char *src) {
    GLuint id=glCreateShader(type);
    glShaderSource(id,1,&src,NULL);
    glCompileShader(id);
    GLint ok=0;
    glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if (ok) glAttachShader(prog,id);
    else {
        char log[512]={0};
        glGetShaderInfoLog(id,sizeof log,NULL,log);
        fprintf(stderr,"Shader compile: %s\n",log);
    }
    glDeleteShader(id);
    return ok!=0;
}

static GLuint link_program(const char *vs,const char *fs) {
    GLuint p=glCreateProgram();
    if (!shader_into(p,GL_VERTEX_SHADER,vs) || !shader_into(p,GL_FRAGMENT_SHADER,fs)) {
        glDeleteProgram(p);
        return 0;
    }
    glBindAttribLocation(p,0,"xy");
    glLinkProgram(p);
    GLint linked=0;
    glGetProgramiv(p,GL_LINK_STATUS,&linked);
    if (!linked) { glDeleteProgram(p); return 0; }
    return p;
}

static const char *PASS_VS=
    "attribute vec2 xy; varying vec2 uv; void main(){gl_Position=vec4(xy,0.,1.);"
    "uv=vec2(.5+.5*xy.x,.5+.5*xy.y);}";

static const char *DOWN_FS=
    "precision mediump float; varying vec2 uv;"
    "uniform sampler2D src; uniform vec2 px;"
    "void main(){"
    "vec2 o=vec2(px.x*1.5,px.y*1.5);"
    "vec3 c0=texture2D(src,uv-o).rgb;"
    "vec3 c1=texture2D(src,uv+vec2(-o.x,o.y)).rgb;"
    "vec3 c2=texture2D(src,uv+vec2(o.x,-o.y)).rgb;"
    "vec3 c3=texture2D(src,uv+o).rgb;"
    "float l0=dot(c0,vec3(0.299,0.587,0.114));"
    "float l1=dot(c1,vec3(0.299,0.587,0.114));"
    "float l2=dot(c2,vec3(0.299,0.587,0.114));"
    "float l3=dot(c3,vec3(0.299,0.587,0.114));"
    "float lm=max(max(l0,l1),max(l2,l3));"
    "vec3 col=mix(c0,c1,float(l1>l0));"
    "col=mix(col,c2,float(l2>max(l0,l1)));"
    "col=mix(col,c3,float(l3>max(max(l0,l1),l2)));"
    "float k=max(lm-0.5,0.0)*2.0;"
    "gl_FragColor=vec4(col*k,1.0);}";

static const char *BLUR_FS=
    "precision mediump float; varying vec2 uv;"
    "uniform sampler2D src; uniform vec2 dir;"
    "void main(){"
    "vec4 c=texture2D(src,uv)*0.227027;"
    "c+=texture2D(src,uv+dir*1.384615)*0.316216;"
    "c+=texture2D(src,uv-dir*1.384615)*0.316216;"
    "c+=texture2D(src,uv+dir*3.230769)*0.070270;"
    "c+=texture2D(src,uv-dir*3.230769)*0.070270;"
    "gl_FragColor=c;}";

static bool ensure_bloom(void) {
    if (bloom_tex[0]) return true;
    if (bloom_failed) return false;
    bloom_w=display_w/4; bloom_h=display_h/4;
    if (bloom_w<64) bloom_w=64;
    if (bloom_h<64) bloom_h=64;
    down_prog=link_program(PASS_VS,DOWN_FS);
    blur_prog=link_program(PASS_VS,BLUR_FS);
    if (!down_prog || !blur_prog) { bloom_failed=true; return false; }
    down_px=glGetUniformLocation(down_prog,"px");
    blur_dir=glGetUniformLocation(blur_prog,"dir");
    glUseProgram(down_prog);
    glUniform1i(glGetUniformLocation(down_prog,"src"),0);
    glUniform2f(down_px,1.f/display_w,1.f/display_h);
    glUseProgram(blur_prog);
    glUniform1i(glGetUniformLocation(blur_prog,"src"),0);
    for (int i=0;i<2;i++) {
        glGenTextures(1,&bloom_tex[i]);
        glBindTexture(GL_TEXTURE_2D,bloom_tex[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,bloom_w,bloom_h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        glGenFramebuffers(1,&bloom_fbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER,bloom_fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,bloom_tex[i],0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr,"PSO bloom FBO incomplete\n");
            bloom_failed=true;
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    return true;
}

static bool fx_pass(GLuint prog,GLuint src_tex,GLuint fbo,int w,int h,
                    GLint dir_loc,float dx,float dy) {
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glViewport(0,0,w,h);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,src_tex);
    if (dir_loc>=0) glUniform2f(dir_loc,dx,dy);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glDisableVertexAttribArray(0);
    return glGetError()==GL_NO_ERROR;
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
    if (!shader_into(program,GL_VERTEX_SHADER,
        "attribute vec2 xy; varying vec2 uv; void main(){gl_Position=vec4(xy,0.,1.);"
        "uv=vec2(.5+.5*xy.x,.5-.5*xy.y);}") ||
        !shader_into(program,GL_FRAGMENT_SHADER,
        "precision mediump float; varying vec2 uv; uniform sampler2D ui;"
        "uniform sampler2D bloom;"
        "uniform float scan,vig,lines,curve,fringe,bloom_amt;"
        "vec2 warp(vec2 uv){vec2 d=uv-vec2(0.5);return vec2(0.5)+d*(1.0+curve*dot(d,d));}"
        "void main(){vec2 d=uv-vec2(0.5);"
        "float r2=dot(d,d);"
        "vec2 w=warp(uv);"
        "float od=max(max(-w.x,w.x-1.0),max(-w.y,w.y-1.0));"
        "float edge=1.0-step(0.0002,od);"
        "float ca=fringe*r2;"
        "vec4 c;"
        "c.r=texture2D(ui,w+vec2(ca,0.)).r;"
        "vec4 g=texture2D(ui,w);"
        "c.g=g.g; c.a=g.a;"
        "c.b=texture2D(ui,w-vec2(ca,0.)).b;"
        "float s=1.0-scan*0.5*(0.5+0.5*sin(uv.y*lines*6.2831853));"
        "float bx=smoothstep(0.0,0.02,uv.x)*smoothstep(1.0,0.98,uv.x);"
        "float by=smoothstep(0.0,0.02,uv.y)*smoothstep(1.0,0.98,uv.y);"
        "c.rgb*=s*(1.0-vig*r2*1.6)*edge;"
        "c.rgb+=texture2D(bloom,w).rgb*bloom_amt*2.0*edge*bx*by;"
        "c.a*=edge;"
        "gl_FragColor=c;}")) return false;
    glBindAttribLocation(program,0,"xy");
    glLinkProgram(program);
    GLint linked;
    glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if (!linked) return false;
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program,"bloom"),1);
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

void display_effects(float scan,float vig,float lines,float curve,float fringe,float bloom) {
    if (bloom<0.f||bloom>1.f||!isfinite(bloom)) bloom=0.f;
    bloom_amt=bloom;
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"scan"),scan);
        glUniform1f(glGetUniformLocation(program,"vig"),vig);
        glUniform1f(glGetUniformLocation(program,"lines"),lines);
        glUniform1f(glGetUniformLocation(program,"curve"),curve);
        glUniform1f(glGetUniformLocation(program,"fringe"),fringe);
        glUniform1f(glGetUniformLocation(program,"bloom_amt"),bloom_amt);
    }
}

void display_set_bloom(float bloom) {
    if (bloom<0.f||bloom>1.f||!isfinite(bloom)) bloom=0.f;
    bloom_amt=bloom;
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"bloom_amt"),bloom_amt);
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
    bool bloom=bloom_amt>0.f && ensure_bloom() &&
        fx_pass(down_prog,src,bloom_fbo[0],bloom_w,bloom_h,-1,0.f,0.f) &&
        fx_pass(blur_prog,bloom_tex[0],bloom_fbo[1],bloom_w,bloom_h,blur_dir,1.f/bloom_w,0.f) &&
        fx_pass(blur_prog,bloom_tex[1],bloom_fbo[0],bloom_w,bloom_h,blur_dir,0.f,1.f/bloom_h);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,display_w,display_h);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,src);
    if (bloom) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D,bloom_tex[0]);
        glActiveTexture(GL_TEXTURE0);
    }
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
            if (down_prog) glDeleteProgram(down_prog);
            if (blur_prog) glDeleteProgram(blur_prog);
            for (int i=0;i<2;i++) {
                if (bloom_fbo[i]) glDeleteFramebuffers(1,&bloom_fbo[i]);
                if (bloom_tex[i]) glDeleteTextures(1,&bloom_tex[i]);
            }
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
void display_effects(float scan,float vig,float lines,float curve,float fringe,float bloom) {
    (void)scan;(void)vig;(void)lines;(void)curve;(void)fringe;(void)bloom;
}
void display_set_bloom(float bloom) { (void)bloom; }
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
