#include "display.h"
#ifdef PSO_TV
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static IDirectFB *dfb;
static IDirectFBDisplayLayer *layer;
static IDirectFBWindow *window;
static IDirectFBSurface *surface;
static EGLDisplay display=EGL_NO_DISPLAY;
static EGLSurface target=EGL_NO_SURFACE;
static EGLContext context=EGL_NO_CONTEXT;
static GLuint texture,program;
static int display_w,display_h;
static int orig_w,orig_h;
static bool direct_mode;
static const GLfloat quad[]={-1,-1,1,-1,-1,1,1,1};

/* Bloom: canvas -> quarter-res brightpass -> H blur -> V blur -> add in
   the composite shader. All passes reuse the same fullscreen quad. */
static GLuint down_prog,blur_prog;
static GLint down_px,blur_dir;
static GLuint bloom_tex[2],bloom_fbo[2];
static int bloom_w,bloom_h;
static float bloom_amt;
static bool bloom_failed;

/* Fast mode: the composite shader renders into a 720p FBO, then a plain
   blit upscales to the layer. ~4x fewer fragment shader pixels; the
   setting is live-switchable because nothing is reallocated. */
static GLuint scene_prog,scene_tex,scene_fbo;
static const int scene_w=1280,scene_h=720;
static bool fast_mode,scene_failed;
static float warp_x_u=0.0276f,warp_y_u=0.0414f,corner_u=0.0001f;

/* FX bake: the edge mask + vignette gain depend only on uv, never on the
   frame content, and tolerate 8-bit storage. They are rendered once into
   fx_tex (b=edge mask, a=vignette*edge gain) and rebaked only when a
   related uniform changes. The composite still computes the warp
   analytically: warped coords exceed [0,1] and need more than 8 bits of
   precision, so baking them caused banding/pixelation. Scanlines and
   fringe also stay analytic (high frequency). */
static GLuint fx_prog,fx_tex,fx_fbo;
static GLuint lut_tex;
static float eff_gamma=1.f;
static float eff_vig,eff_curve,eff_scan,eff_lines;
static bool fx_dirty=true;
static void bake_fx(void);
static void upload_gamma_lut(float g);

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

/* Same uv convention as the composite program so fx_tex texels align
   1:1 with composite pixels. */
static const char *COMP_VS=
    "attribute vec2 xy; varying vec2 uv; void main(){gl_Position=vec4(xy,0.,1.);"
    "uv=vec2(.5+.5*xy.x,.5-.5*xy.y);}";

static const char *FX_FS=
    "precision mediump float; varying vec2 uv;"
    "uniform float curve,vig,scan,lines,warp_x,warp_y,corner;"
    "vec2 warp(vec2 uv){vec2 p=(uv-vec2(0.5))*2.0;"
    "p*=vec2(1.0+p.y*p.y*warp_x,1.0+p.x*p.x*warp_y);return p*0.5+0.5;}"
    "void main(){vec2 d=uv-vec2(0.5);"
    "float r2=dot(d,d);"
    "vec2 w=curve>0.001?warp(uv):uv;"
    "float od=max(max(-w.x,w.x-1.0),max(-w.y,w.y-1.0));"
    "float edge=1.0-step(0.0002,od);"
    "if(curve>0.001&&edge>0.5){vec2 corn=min(w,vec2(1.0)-w);"
    "corn.x=corner/max(corn.x,0.000001);"
    "edge=corn.y>corn.x?1.0:0.0;}"
    "float gain=(1.0-vig*r2*1.6)*edge;"
    "float sf=1.0;"
    "if(scan>0.001){float t=1.0-abs(fract(uv.y*lines)*2.0-1.0);sf=1.0-scan*0.5*t;}"
    "float bz=smoothstep(0.0,0.02,min(min(uv.x,1.0-uv.x),min(uv.y,1.0-uv.y)));"
    "gl_FragColor=vec4(bz,sf,edge,gain);}";

static const char *DOWN_FS=
    "precision mediump float; varying vec2 uv;"
    "uniform sampler2D src; uniform vec2 px; uniform vec4 cut;"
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
    "if(uv.x>cut.x&&uv.x<cut.z&&uv.y>cut.y&&uv.y<cut.w)k=0.0;"
    "gl_FragColor=vec4(col*k,1.0);}";

static const char *BLIT_FS=
    "precision mediump float; varying vec2 uv;"
    "uniform sampler2D src;"
    "void main(){gl_FragColor=texture2D(src,uv);}";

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
    bloom_w=display_w/8; bloom_h=display_h/8;
    if (bloom_w<64) bloom_w=64;
    if (bloom_h<64) bloom_h=64;
    down_prog=link_program(PASS_VS,DOWN_FS);
    blur_prog=link_program(PASS_VS,BLUR_FS);
    if (!down_prog || !blur_prog) { bloom_failed=true; return false; }
    down_px=glGetUniformLocation(down_prog,"px");
    blur_dir=glGetUniformLocation(blur_prog,"dir");
    glUseProgram(down_prog);
    glUniform1i(glGetUniformLocation(down_prog,"src"),0);
    /* px = half a bloom texel in uv units: tap spread stays ~4 src px
       regardless of canvas supersampling. */
    glUniform2f(down_px,0.5f/bloom_w,0.5f/bloom_h);
    /* HUD boxes (FPS + temp/freq) live at the top-right of the canvas;
       zero their brightpass so the changing digits do not shimmer. */
    GLint cut=glGetUniformLocation(down_prog,"cut");
    float x0=1560.f/display_w,y0=8.f/display_h,x1=1920.f/display_w,y1=80.f/display_h;
    if (x1>1.f)x1=1.f; if (x0>=x1||y0>=y1){x0=0.f;y0=0.f;x1=-1.f;y1=-1.f;}
    glUniform4f(cut,x0,y0,x1,y1);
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

static bool ensure_scene(void) {
    if (scene_tex) return true;
    if (scene_failed) return false;
    scene_prog=link_program(PASS_VS,BLIT_FS);
    if (!scene_prog) { scene_failed=true; return false; }
    glUseProgram(scene_prog);
    glUniform1i(glGetUniformLocation(scene_prog,"src"),0);
    glGenTextures(1,&scene_tex);
    glBindTexture(GL_TEXTURE_2D,scene_tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,scene_w,scene_h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glGenFramebuffers(1,&scene_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,scene_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,scene_tex,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
        scene_failed=true;
        return false;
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
    /* No glGetError here: it can stall the pipeline every frame. */
    return true;
}

bool display_open(int width,int height,int layer_index) {
    DFBDisplayLayerConfig info;
    if (DirectFBInit(NULL,NULL) || DirectFBCreate(&dfb) ||
        dfb->GetDisplayLayer(dfb,layer_index,&layer)) return false;
    /* Fast path on DLID1 (same idea as tools/pip/fhd_ge.c): layer-direct
       surface, no window manager, triple-buffered flips at the 60 Hz
       hardware overlay rate. dlidhold yields the layer during pso
       sessions; we take admin and assert 1080p30. PSO_DFB_WINDOW=1
       forces the old windowed path for comparison. */
    bool direct = layer_index!=0 && !getenv("PSO_DFB_WINDOW");
    direct_mode=direct;
    if (direct) {
        layer->SetCooperativeLevel(layer,DLSCL_ADMINISTRATIVE);
        DFBDisplayLayerConfig lc;
        if (layer->GetConfiguration(layer,&lc)==DFB_OK) {
            orig_w=lc.width;orig_h=lc.height;
            int ch=0;
            if (lc.width!=1920||lc.height!=1080) {
                lc.flags=DLCONF_WIDTH|DLCONF_HEIGHT;
                lc.width=1920;lc.height=1080;ch=1;
            }
            if (lc.buffermode!=DLBM_TRIPLE) {
                lc.flags|=DLCONF_BUFFERMODE;lc.buffermode=DLBM_TRIPLE;ch=1;
            }
            if (ch) {
                DFBDisplayLayerConfigFlags failed=0;
                if (layer->TestConfiguration(layer,&lc,&failed)==DFB_OK)
                    layer->SetConfiguration(layer,&lc);
            }
        }
        if (layer->GetConfiguration(layer,&info)!=DFB_OK ||
            info.width<=0 || info.height<=0) return false;
    } else if (layer->SetCooperativeLevel(layer,DLSCL_SHARED) ||
               layer->GetConfiguration(layer,&info) ||
               info.width<=0 || info.height<=0) return false;
    fprintf(stderr,"PSO canvas %dx%d, DirectFB layer %dx%d%s\n",
            width,height,info.width,info.height,direct?" direct":"");
    if (direct) {
        if (layer->GetSurface(layer,&surface)) return false;
    } else {
    DFBWindowDescription w={
        .flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY,
        .caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS,
        .width=info.width,.height=info.height,.pixelformat=DSPF_ARGB
    };
    if (layer->CreateWindow(layer,&w,&window) || window->GetSurface(window,&surface)) return false;
    }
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
        "uniform sampler2D bloom;uniform sampler2D fx;uniform sampler2D lut;"
        "uniform float curve,fringe,bloom_amt,gamma,warp_x,warp_y,corner;"
        "vec2 warp(vec2 uv){vec2 p=(uv-vec2(0.5))*2.0;"
        "p*=vec2(1.0+p.y*p.y*warp_x,1.0+p.x*p.x*warp_y);return p*0.5+0.5;}"
        "void main(){"
        "vec4 wm=texture2D(fx,uv);"
        "float edge=wm.b;"
        "vec2 w=curve>0.001?warp(uv):uv;"
        "vec4 c;"
        "if(fringe>0.001){float ca=fringe*dot(uv-vec2(0.5),uv-vec2(0.5));"
        "c.r=texture2D(ui,w+vec2(ca,0.)).r;"
        "vec4 g=texture2D(ui,w);"
        "c.g=g.g;c.a=g.a;"
        "c.b=texture2D(ui,w-vec2(ca,0.)).b;}"
        "else c=texture2D(ui,w);"
        "c.rgb*=wm.a*wm.g;"
        "if(bloom_amt>0.001){"
        "c.rgb+=texture2D(bloom,w).rgb*bloom_amt*2.0*edge*wm.r;}"
        "c.a=mix(1.0,c.a,edge);"
        "if(gamma<0.999||gamma>1.001)"
        "c.rgb=vec3(texture2D(lut,vec2(c.r,0.5)).r,"
        "texture2D(lut,vec2(c.g,0.5)).r,"
        "texture2D(lut,vec2(c.b,0.5)).r);"
        "gl_FragColor=c;}")) return false;
    glBindAttribLocation(program,0,"xy");
    glLinkProgram(program);
    GLint linked;
    glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if (!linked) return false;
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program,"bloom"),1);
    glUniform1i(glGetUniformLocation(program,"fx"),2);
    glUniform1i(glGetUniformLocation(program,"lut"),3);
    glUniform1f(glGetUniformLocation(program,"gamma"),eff_gamma);
    glUniform1f(glGetUniformLocation(program,"warp_x"),warp_x_u);
    glUniform1f(glGetUniformLocation(program,"warp_y"),warp_y_u);
    glUniform1f(glGetUniformLocation(program,"corner"),corner_u);
    display_w=info.width;display_h=info.height;
    fx_prog=link_program(COMP_VS,FX_FS);
    if (!fx_prog) return false;
    glGenTextures(1,&fx_tex);
    glBindTexture(GL_TEXTURE_2D,fx_tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,display_w,display_h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glGenFramebuffers(1,&fx_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,fx_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,fx_tex,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glGenTextures(1,&lut_tex);
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,256,1,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    upload_gamma_lut(eff_gamma);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glActiveTexture(GL_TEXTURE0);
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
    return glGetError()==GL_NO_ERROR && (direct || !window->RaiseToTop(window));
}

void display_effects(float scan,float vig,float lines,float curve,float fringe,float bloom) {
    if (bloom<0.f||bloom>1.f||!isfinite(bloom)) bloom=0.f;
    bloom_amt=bloom;
    eff_vig=vig;eff_curve=curve;eff_scan=scan;eff_lines=lines;fx_dirty=true;
    if (program) {
        glUseProgram(program);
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

void display_set_curve(float curve) {
    if (curve<0.f||curve>2.f||!isfinite(curve)) curve=0.f;
    eff_curve=curve;fx_dirty=true;
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"curve"),curve);
    }
}

void display_set_scan(float scan) {
    if (scan<0.f||scan>1.f||!isfinite(scan)) scan=0.f;
    eff_scan=scan;fx_dirty=true;
}

void display_set_fast(int fast) { fast_mode=fast!=0; }

bool display_is_direct(void) { return direct_mode; }

void display_set_gamma(float gamma) {
    if (gamma<0.5f||gamma>2.f||!isfinite(gamma)) gamma=1.f;
    eff_gamma=gamma;
    if (lut_tex) upload_gamma_lut(gamma);
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"gamma"),gamma);
    }
}

void display_set_warp(float wx,float wy,float corner) {
    if (wx<0.f||wx>0.08f||!isfinite(wx)) wx=0.0276f;
    if (wy<0.f||wy>0.10f||!isfinite(wy)) wy=0.0414f;
    if (corner<0.f||corner>0.02f||!isfinite(corner)) corner=0.0001f;
    warp_x_u=wx;warp_y_u=wy;corner_u=corner;
    fx_dirty=true;
    if (program) {
        glUseProgram(program);
        glUniform1f(glGetUniformLocation(program,"warp_x"),wx);
        glUniform1f(glGetUniformLocation(program,"warp_y"),wy);
        glUniform1f(glGetUniformLocation(program,"corner"),corner);
    }
}

bool display_frame(SDL_Surface *s) {
    static bool visible;
    if (s->pitch!=s->w*4) return false;
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,s->w,s->h,GL_RGBA,GL_UNSIGNED_BYTE,s->pixels);
    bake_fx();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,fx_tex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glActiveTexture(GL_TEXTURE0);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (glGetError()!=GL_NO_ERROR || !eglSwapBuffers(display,target)) return false;
    if (!visible) visible=window ? window->SetOpacity(window,255)==DFB_OK : true;
    return visible;
}

/* Gamma as a 256-entry LUT: pow() per channel per pixel is expensive on
   the Mali-400; three filtered taps on a 1D ramp are much cheaper and
   LINEAR filtering keeps the curve smooth. Rebuilt only when gamma
   changes. */
static void upload_gamma_lut(float g) {
    unsigned char px[256*4];
    float inv=1.f/g;
    for (int i=0;i<256;i++) {
        float v=powf((float)i/255.f,inv);
        px[i*4]=px[i*4+1]=px[i*4+2]=(unsigned char)(v*255.f+0.5f);
        px[i*4+3]=255;
    }
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,256,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
}

/* Re-render the uv-only FX map (warp + edge mask + vignette gain) into
   fx_tex. Cheap: it only runs when a related setting changes. */
static void bake_fx(void) {
    if (!fx_dirty || !fx_prog || !fx_fbo) return;
    fx_dirty=false;
    glBindFramebuffer(GL_FRAMEBUFFER,fx_fbo);
    glViewport(0,0,display_w,display_h);
    glUseProgram(fx_prog);
    glUniform1f(glGetUniformLocation(fx_prog,"curve"),eff_curve);
    glUniform1f(glGetUniformLocation(fx_prog,"vig"),eff_vig);
    glUniform1f(glGetUniformLocation(fx_prog,"scan"),eff_scan);
    glUniform1f(glGetUniformLocation(fx_prog,"lines"),eff_lines);
    glUniform1f(glGetUniformLocation(fx_prog,"warp_x"),warp_x_u);
    glUniform1f(glGetUniformLocation(fx_prog,"warp_y"),warp_y_u);
    glUniform1f(glGetUniformLocation(fx_prog,"corner"),corner_u);
    glDisable(GL_BLEND);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(0,0,display_w,display_h);
}

bool display_frame_gl(unsigned int src,int tex_w,int tex_h) {
    static bool visible;
    static unsigned bloom_tick;
    (void)tex_w;(void)tex_h;
    /* Bloom is recomputed every other frame: the 240x135 blur is soft
       enough that one frame of lag is invisible, and the three tiny
       passes are skipped on off frames. */
    bool bloom=bloom_amt>0.f && ensure_bloom() &&
        (++bloom_tick&1 ?
          (fx_pass(down_prog,src,bloom_fbo[0],bloom_w,bloom_h,-1,0.f,0.f) &&
           fx_pass(blur_prog,bloom_tex[0],bloom_fbo[1],bloom_w,bloom_h,blur_dir,1.f/bloom_w,0.f) &&
           fx_pass(blur_prog,bloom_tex[1],bloom_fbo[0],bloom_w,bloom_h,blur_dir,0.f,1.f/bloom_h))
          : true);
    bool fast=fast_mode && ensure_scene();
    bake_fx();
    glBindFramebuffer(GL_FRAMEBUFFER,fast?scene_fbo:0);
    glViewport(0,0,fast?scene_w:display_w,fast?scene_h:display_h);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,src);
    if (bloom) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D,bloom_tex[0]);
        glActiveTexture(GL_TEXTURE0);
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,fx_tex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (fast) {
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glViewport(0,0,display_w,display_h);
        glUseProgram(scene_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,scene_tex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
    if (!eglSwapBuffers(display,target)) return false;
    if (!visible) visible=window ? window->SetOpacity(window,255)==DFB_OK : true;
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
            if (scene_prog) glDeleteProgram(scene_prog);
            if (scene_fbo) glDeleteFramebuffers(1,&scene_fbo);
            if (scene_tex) glDeleteTextures(1,&scene_tex);
            if (fx_prog) glDeleteProgram(fx_prog);
            if (fx_fbo) glDeleteFramebuffers(1,&fx_fbo);
            if (fx_tex) glDeleteTextures(1,&fx_tex);
            if (lut_tex) glDeleteTextures(1,&lut_tex);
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
    if (surface) {
        /* The hardware keeps scanning the last flipped buffer after we
           die: leave a fully transparent black frame, then drop the
           layer opacity (direct path only — on the windowed path the
           layer is shared and must stay visible). */
        void *p=NULL;
        int pitch=0;
        if (surface->Lock(surface,DSLF_WRITE,&p,&pitch)==DFB_OK && p) {
            memset(p,0,(size_t)pitch*display_h);
            surface->Unlock(surface);
            surface->Flip(surface,NULL,(DFBSurfaceFlipFlags)0);
        }
        ok &= !surface->Release(surface);
    }
    if (direct_mode && layer) layer->SetOpacity(layer,0);
    if (window) ok &= !window->Release(window);
    if (layer) {
        if (direct_mode && orig_w && orig_h &&
            (orig_w!=display_w || orig_h!=display_h)) {
            DFBDisplayLayerConfig lc;
            if (layer->GetConfiguration(layer,&lc)==DFB_OK) {
                lc.flags=DLCONF_WIDTH|DLCONF_HEIGHT;
                lc.width=orig_w;lc.height=orig_h;
                layer->SetConfiguration(layer,&lc);
            }
        }
        ok &= !layer->Release(layer);
    }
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
void display_set_curve(float curve) { (void)curve; }
void display_set_scan(float scan) { (void)scan; }
void display_set_fast(int fast) { (void)fast; }
void display_set_gamma(float gamma) { (void)gamma; }
bool display_is_direct(void) { return false; }
void display_set_warp(float wx,float wy,float corner) { (void)wx;(void)wy;(void)corner; }
bool display_frame(SDL_Surface *s) {
    (void)s;
    return false;
}
bool display_frame_gl(unsigned int tex,int w,int h) {
    (void)tex;(void)w;(void)h;
    return false;
}
bool display_close(void) {
    SDL_DestroyWindow(window);
    return true;
}
#endif
