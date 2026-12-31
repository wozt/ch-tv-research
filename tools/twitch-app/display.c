#include "display.h"
#ifdef PSO_TV
#include <directfb.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static IDirectFB *dfb;
static bool dfb_ready;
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

/* Fast mode: the composite shader renders into a reduced-res FBO
   (900p or 720p), then a plain blit upscales to the layer. Fewer
   fragment shader pixels; live-switchable, the FBO is recreated when
   the requested size changes. */
static GLuint scene_prog,scene_tex,scene_fbo;
static int scene_w=1280,scene_h=720;   /* requested fast-path size */
static int scene_aw=0,scene_ah=0;      /* allocated texture size */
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

/* Retro FX: all params default to 0 which makes every shader branch a
   no-op, so the disabled cost is a handful of uniform compares. Geometric
   effects (breathing/roll/sync/jitter) move only the ui sample coord `w`;
   the fx mask, bloom and lut stay screen-fixed. */
static RetroFx retro_fx;
static bool retro_dirty=true;
static float retro_frame_power,retro_frame_jitter;
/* Retro chain: composite (with fused retro code) -> retro_fbo, then a
   trivial blit -> screen. retro_rw/rh == display (native 1080p). */
static GLuint retro_tex,retro_fbo;
static GLuint retro2_tex,retro2_fbo,up_prog;
static GLuint rows_tex;
static int rows_h;
static int retro_rw,retro_rh;
static bool retro_failed;
/* Main retro pass keeps only per-pixel work (ghost, jitter, power);
   every row-constant effect is baked into rows_tex on the CPU. */
static GLint cp_loc[8],rx_retro_loc;
enum { RX_JITUV=0,RX_GHOST,RX_GPXUV,RX_POWER,RX_COUNT };
static const char *const rx_names[RX_COUNT]={
    "r_jituv","r_ghost","r_gpxuv","r_power" };
static uint32_t retro_power_start;
static bool retro_power_active;
static uint32_t retro_j_next,retro_j_until,retro_j_rng=1;
static int retro_j_sign=1;

static uint32_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint32_t)(ts.tv_sec*1000ull+ts.tv_nsec/1000000ull);
}
static uint32_t retro_rand(void) {
    retro_j_rng=retro_j_rng*1664525u+1013904223u;
    return retro_j_rng;
}

/* CPU replica of the shader's rhash() so band/flicker patterns can be
   baked into lookup textures once per time slot instead of per pixel. */
static float rx_fract(float v) { return v-floorf(v); }
static float rx_hash(float x,float y) {
    float qx=rx_fract(x*0.1031f),qy=rx_fract(y*0.1031f),qz=qx;
    float d=qx*(qy+33.33f)+qy*(qz+33.33f)+qz*(qx+33.33f);
    qx+=d;qy+=d;qz+=d;
    return rx_fract((qx+qy)*qz);
}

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
    if (scene_tex && scene_aw==scene_w && scene_ah==scene_h) return true;
    if (scene_fbo) { glDeleteFramebuffers(1,&scene_fbo); scene_fbo=0; }
    if (scene_tex) { glDeleteTextures(1,&scene_tex); scene_tex=0; }
    if (scene_failed) return false;
    if (!scene_prog) {
        scene_prog=link_program(PASS_VS,BLIT_FS);
        if (!scene_prog) { scene_failed=true; return false; }
        glUseProgram(scene_prog);
        glUniform1i(glGetUniformLocation(scene_prog,"src"),0);
    }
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
    scene_aw=scene_w;scene_ah=scene_h;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    return true;
}

static bool ensure_retro(void) {
    if (retro_tex) return true;
    if (retro_failed) return false;
    if (!up_prog) {
        /* Trivial blit used by both retro paths: fused composite ->
           retro_fbo (1080p) or scene_fbo (720p fast), then this shader
           copies the result to the screen. */
        up_prog=link_program(PASS_VS,BLIT_FS);
        if (!up_prog) { retro_failed=true; return false; }
        glUseProgram(up_prog);
        glUniform1i(glGetUniformLocation(up_prog,"src"),0);
        /* rows_tex: 1x512 NEAREST (power-of-two height: NPOT textures
           hit a slow path on the Mali-400). Each row covers ~2 screen
           lines — plenty for 70-line bands and the smooth glow. */
        rows_h=512;
        glGenTextures(1,&rows_tex);
        glBindTexture(GL_TEXTURE_2D,rows_tex);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,rows_h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    }
    /* Retro chain at native resolution: composite (with fused retro
       code, gated by r_retro) -> retro_fbo, then a trivial blit. */
    retro_rw=display_w;retro_rh=display_h;
    for (int pass=0;pass<1;pass++) {
        GLuint *tex=pass?&retro2_tex:&retro_tex,*fbo=pass?&retro2_fbo:&retro_fbo;
        glGenTextures(1,tex);
        glBindTexture(GL_TEXTURE_2D,*tex);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,retro_rw,retro_rh,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        glGenFramebuffers(1,fbo);
        glBindFramebuffer(GL_FRAMEBUFFER,*fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,*tex,0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
            retro_failed=true;
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    retro_dirty=true;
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

/* DirectFBInit/DirectFBCreate happen once per process and survive
   display_release(): only the layer/surface/EGL side is handed back
   and re-acquired, so an app can give the plane to another client
   (omx-fhd video) and take it back without re-initializing DirectFB. */
static bool dfb_init(void) {
    if (!dfb_ready) {
        if (DirectFBInit(NULL,NULL) || DirectFBCreate(&dfb)) return false;
        dfb_ready = true;
    }
    return true;
}

static bool display_acquire(int width,int height,int layer_index) {
    DFBDisplayLayerConfig info;
    fprintf(stderr,"PSO display_open enter %dx%d layer %d\n",width,height,layer_index);
    if (dfb->GetDisplayLayer(dfb,layer_index,&layer)) return false;
    /* Fast path on DLID1 (same idea as tools/pip/fhd_ge.c): layer-direct
       surface, no window manager, triple-buffered flips at the 60 Hz
       hardware overlay rate. dlidhold yields the layer during pso
       sessions; we take admin and assert 1080p30. PSO_DFB_WINDOW=1
       forces the old windowed path for comparison. */
    bool direct = layer_index!=0 && !getenv("PSO_DFB_WINDOW");
    direct_mode=direct;
    if (direct) {
        DFBResult coop = layer->SetCooperativeLevel(layer,DLSCL_ADMINISTRATIVE);
        if (coop != DFB_OK)
            fprintf(stderr,"PSO display_open: SetCooperativeLevel=0x%x\n",coop);
        /* A previous client's display_close drops layer opacity to 0 in
         * direct mode; re-assert visibility so we never render into an
         * invisible plane. */
        layer->SetOpacity(layer,255);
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
                DFBResult tr=layer->TestConfiguration(layer,&lc,&failed);
                if (tr!=DFB_OK)
                    fprintf(stderr,"PSO display_open: TestConfiguration=0x%x failed=0x%x\n",tr,failed);
                else {
                    DFBResult sr=layer->SetConfiguration(layer,&lc);
                    if (sr!=DFB_OK)
                        fprintf(stderr,"PSO display_open: SetConfiguration=0x%x\n",sr);
                }
            }
        } else fprintf(stderr,"PSO display_open: GetConfiguration failed\n");
        if (layer->GetConfiguration(layer,&info)!=DFB_OK ||
            info.width<=0 || info.height<=0) return false;
    } else if (layer->SetCooperativeLevel(layer,DLSCL_SHARED) ||
               layer->GetConfiguration(layer,&info) ||
               info.width<=0 || info.height<=0) return false;
    fprintf(stderr,"PSO canvas %dx%d, DirectFB layer %dx%d%s\n",
            width,height,info.width,info.height,direct?" direct":"");
    if (direct) {
        DFBResult gs=layer->GetSurface(layer,&surface);
        if (gs!=DFB_OK) { fprintf(stderr,"PSO display_open: GetSurface=0x%x\n",gs); return false; }
    } else {
    DFBWindowDescription w={
        .flags=DWDESC_CAPS|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_PIXELFORMAT|DWDESC_POSX|DWDESC_POSY,
        .caps=DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS,
        .width=info.width,.height=info.height,.pixelformat=DSPF_ARGB
    };
    if (layer->CreateWindow(layer,&w,&window) || window->GetSurface(window,&surface)) return false;
    }
    fprintf(stderr,"PSO dbg: surface ok, egl init\n");
    display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig config;
    EGLint n;
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint es2[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    if (!eglInitialize(display,NULL,NULL) || !eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(display,attrs,&config,1,&n) || !n) return false;
    fprintf(stderr,"PSO dbg: egl surfaces\n");
    target=eglCreateWindowSurface(display,config,(EGLNativeWindowType)surface,NULL);
    context=eglCreateContext(display,config,EGL_NO_CONTEXT,es2);
    if (target==EGL_NO_SURFACE || context==EGL_NO_CONTEXT ||
        !eglMakeCurrent(display,target,target,context)) return false;
    fprintf(stderr,"PSO dbg: egl current, gl init\n");
    program=glCreateProgram();
    if (!shader_into(program,GL_VERTEX_SHADER,
        "attribute vec2 xy; varying vec2 uv; void main(){gl_Position=vec4(xy,0.,1.);"
        "uv=vec2(.5+.5*xy.x,.5-.5*xy.y);}") ||
        !shader_into(program,GL_FRAGMENT_SHADER,
        "precision mediump float; varying vec2 uv; uniform sampler2D ui;"
        "uniform sampler2D bloom;uniform sampler2D fx;uniform sampler2D lut;"
        "uniform sampler2D rows;"
        "uniform float curve,fringe,bloom_amt,gamma,warp_x,warp_y,corner;"
        "uniform float r_retro,r_jituv,r_ghost,r_gpxuv,r_power;"
        "vec2 warp(vec2 uv){vec2 p=(uv-vec2(0.5))*2.0;"
        "p*=vec2(1.0+p.y*p.y*warp_x,1.0+p.x*p.x*warp_y);return p*0.5+0.5;}"
        "void main(){"
        "vec4 wm=texture2D(fx,uv);"
        "float edge=wm.b;"
        "vec2 w=curve>0.001?warp(uv):uv;"
        "vec4 rw=vec4(0.5,0.0,1.0,0.0);"
        "if(r_retro>0.5){rw=texture2D(rows,vec2(0.5,1.0-uv.y));"
        "w.x+=rw.r*0.01-0.005+r_jituv;}"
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
        "if(r_retro>0.5){"
        "if(r_ghost>0.001){vec2 gp=clamp(w-vec2(r_gpxuv,0.0),vec2(0.0),vec2(1.0));"
        "c.rgb=mix(c.rgb,texture2D(ui,gp).rgb,r_ghost*0.5);}"
        "c.rgb=c.rgb*rw.b+vec3(rw.g);"
        "if(r_power<0.999){float h=max(0.001,r_power);"
        "float pw=smoothstep(0.0,0.2,r_power);vec2 d=abs(uv-0.5);"
        "float pm=step(d.y,h*0.5)*step(d.x,pw*0.5)*min(1.0,r_power*5.0);"
        "c.rgb*=pm;c.a*=pm;}}"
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
    /* Retro FX fused into the composite (gated by r_retro): rows_tex on
       unit 4, per-frame uniforms on `program`. */
    glUniform1i(glGetUniformLocation(program,"rows"),4);
    for (int i=0;i<RX_COUNT;i++)
        cp_loc[i]=glGetUniformLocation(program,rx_names[i]);
    rx_retro_loc=glGetUniformLocation(program,"r_retro");
    display_w=info.width;display_h=info.height;
    fprintf(stderr,"PSO dbg: program linked\n");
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
    /* Dither is ON by default in GL and costs fill rate on every pass;
       our content does not need it. */
    glDisable(GL_DITHER);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
    fprintf(stderr,"PSO dbg: acquire done glerr=%x\n",glGetError());
    return glGetError()==GL_NO_ERROR && (direct || !window->RaiseToTop(window));
}

bool display_open(int width,int height,int layer_index) {
    if (!dfb_init()) return false;
    return display_acquire(width,height,layer_index);
}

bool display_resume(int width,int height,int layer_index) {
    /* Same acquire path as display_open but requires the DirectFB
       client to still be held (i.e. after display_release, not after
       display_close). */
    if (!dfb_ready) return false;
    return display_acquire(width,height,layer_index);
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

/* Render resolution index: 0 = native 1080p, 1 = 900p (1600x900),
   2 = 720p (1280x720). The scene FBO is recreated lazily by
   ensure_scene() when the requested size changes. */
void display_set_fast(int fast) {
    fast_mode=fast>0;
    if (fast==1) { scene_w=1600; scene_h=900; }
    else { scene_w=1280; scene_h=720; }
}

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

/* Per-frame uniforms: time, composite resolution, power envelope and the
   CPU-driven jitter offset. Called while `program` is bound. */
static float retro_power_env(uint32_t now) {
    if (!retro_power_active) return 1.f;
    uint32_t el=now-retro_power_start;
    if (el>=2200) { retro_power_active=false; return 1.f; }
    if (el<700) return 1.f-el/700.f;
    if (el<1000) return 0.f;
    return (el-1000)/1200.f;
}

static float retro_jitter_px(uint32_t now) {
    if (retro_fx.jitter<=0.f || retro_fx.jitter_rate<1.f) {
        retro_j_next=0;retro_j_until=0;return 0.f;
    }
    if (!retro_j_next) {
        retro_j_rng=now^0x9e3779b9u;
        retro_j_next=now+1000u*(uint32_t)retro_fx.jitter_rate;
    }
    if ((int32_t)(now-retro_j_next)>=0) {
        retro_j_until=now+(uint32_t)retro_fx.jitter_ms;
        retro_j_sign=(retro_rand()&0x80000000u)?1:-1;
        uint32_t rate=(uint32_t)retro_fx.jitter_rate;
        retro_j_next=now+500u*rate+retro_rand()%(1000u*rate);
    }
    return (int32_t)(retro_j_until-now)>0 ? retro_fx.jitter*4.f*retro_j_sign : 0.f;
}

/* Evaluate once per frame: caches the CPU-driven power/jitter values so
   retro_jitter_px's RNG state is not advanced twice, and reports whether
   the retro pass is needed at all. */
static bool retro_eval(void) {
    uint32_t now=mono_ms();
    retro_frame_power=retro_power_env(now);
    retro_frame_jitter=retro_jitter_px(now);
    const RetroFx *f=&retro_fx;
    return retro_frame_power<0.999f||retro_frame_jitter!=0.f
        ||f->ambient>0.001f||f->flicker>0.001f
        ||f->glow>0.001f||f->dropout>0.001f||f->sync>0.001f
        ||f->jitter>0.001f||f->ghost>0.001f;
}

/* Retro statics on the composite program: ghost offset only
   (per-pixel effect). glUseProgram(program) must be current. */
static void retro_upload_main_statics(const GLint *loc) {
    const RetroFx *f=&retro_fx;
    glUniform1f(loc[RX_GHOST],f->ghost);
    glUniform1f(loc[RX_GPXUV],f->ghost_px/display_w);
}

/* Bake every row-constant retro effect into rows_tex on the CPU:
   r=sync x-offset (packed 0..1 over ±0.005 uv), g=ambient+glow add
   (combined: both are plain adds after the multiplier), b=dropout*
   flicker multiplier. ~2KB upload per frame on texture unit 4. */
static void retro_upload_rows(uint32_t now) {
    float u=(now%3600000u)/1000.f;
    const RetroFx *f=&retro_fx;
    int ss=f->sync_ms>0.5f?(int)(now/f->sync_ms)
        :(int)floorf(u*f->sync_rate);
    int ds=(int)floorf(u*f->dropout_rate);
    float ph=fmodf(u*f->glow_speed*0.10f,1.f);
    float gy=f->glow_mode<0.5f?1.f-ph:f->glow_mode<1.5f?ph
        :ph<0.5f?ph*2.f:(1.f-ph)*2.f;
    float gwi=1.f/fmaxf(f->glow_width*4.f,0.001f);
    float df=fmodf(u*f->dropout_rate,1.f);
    float fw=fminf(fmaxf(f->dropout_fade,0.02f),0.5f);
    float e0=df/fw;e0=e0<0.f?0.f:(e0>1.f?1.f:e0);e0*=e0*(3.f-2.f*e0);
    float e1=(1.f-df)/fw;e1=e1<0.f?0.f:(e1>1.f?1.f:e1);e1*=e1*(3.f-2.f*e1);
    float denv=e0*e1;
    int fs=(int)floorf(u*f->flicker_rate);
    float fmul=f->flicker>0.001f
        ? 1.f-f->flicker*0.3f*rx_hash(fs,3.7f) : 1.f;
    float spxuv=f->sync_px/display_w;
    float dden=1.f-f->dropout_density*0.5f;
    float amb=0.04f*f->ambient;
    static unsigned char px[1200*4];
    for (int y=0;y<rows_h;y++) {
        float wy=(y+0.5f)/rows_h;
        float band=floorf(wy*70.f);
        float dx=0.f;
        if (f->sync>0.001f&&rx_hash(band,(float)ss)>0.94f)
            dx=(rx_hash(band+4.f,(float)ss)-0.5f)*2.f*f->sync*spxuv;
        float pk=(dx+0.005f)/0.01f;
        pk=pk<0.f?0.f:(pk>1.f?1.f:pk);
        float dm=1.f;
        if (f->dropout>0.001f&&rx_hash(band,(float)ds)>dden)
            dm=1.f-f->dropout*f->dropout_depth*denv;
        dm*=fmul;
        float gx=fabsf(wy-gy)*gwi;
        gx=gx<0.f?0.f:(gx>1.f?1.f:gx);
        float gl=f->glow>0.001f?f->glow*0.25f*expf(-16.f*gx*gx):0.f;
        float add=amb+gl; if (add>1.f) add=1.f;
        px[y*4]=(unsigned char)(pk*255.f+0.5f);
        px[y*4+1]=(unsigned char)(add*255.f+0.5f);
        px[y*4+2]=(unsigned char)(dm*255.f+0.5f);
        px[y*4+3]=0;
    }
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D,rows_tex);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,rows_h,
        GL_RGBA,GL_UNSIGNED_BYTE,px);
    glActiveTexture(GL_TEXTURE0);
}

/* Per-frame: bake rows_tex, then upload the two remaining dynamic
   uniforms (jitter offset, power envelope) on `prog`. */
static void retro_tick_uniforms(GLuint prog,const GLint *loc) {
    retro_upload_rows(mono_ms());
    glUseProgram(prog);
    glUniform1f(loc[RX_JITUV],retro_frame_jitter/display_w);
    glUniform1f(loc[RX_POWER],retro_frame_power);
}

void display_set_retro(const RetroFx *fx) {
    if (!fx) return;
    retro_fx=*fx;
    retro_dirty=true;
}

void display_retro_power(void) {
    retro_power_start=mono_ms();
    retro_power_active=true;
}

bool display_frame(SDL_Surface *s) {
    static bool visible;
    if (s->pitch!=s->w*4) return false;
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,s->w,s->h,GL_RGBA,GL_UNSIGNED_BYTE,s->pixels);
    bake_fx();
    bool retro=retro_eval()&&ensure_retro();
    glBindFramebuffer(GL_FRAMEBUFFER,retro?retro_fbo:0);
    glViewport(0,0,retro?retro_rw:display_w,retro?retro_rh:display_h);
    glUseProgram(program);
    glUniform1f(rx_retro_loc,retro?1.f:0.f);
    if (retro) {
        if (retro_dirty) {
            retro_upload_main_statics(cp_loc);retro_dirty=false;
        }
        retro_tick_uniforms(program,cp_loc);
    }
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,fx_tex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,lut_tex);
    glActiveTexture(GL_TEXTURE0);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (retro) {
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glViewport(0,0,display_w,display_h);
        glUseProgram(up_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,retro_tex);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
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
    bool retro=retro_eval()&&ensure_retro();
    bool fast=fast_mode && ensure_scene();
    bake_fx();
    /* Retro FX is always fused into the composite program — at 1080p it
       renders into retro_fbo then gets blitted; at 720p (fast) it renders
       into scene_fbo and the upscale blit carries the FX along. One
       shader path for both resolutions. */
    glBindFramebuffer(GL_FRAMEBUFFER,fast?scene_fbo:(retro?retro_fbo:0));
    glViewport(0,0,fast?scene_w:(retro?retro_rw:display_w),
               fast?scene_h:(retro?retro_rh:display_h));
    glUseProgram(program);
    glUniform1f(rx_retro_loc,retro?1.f:0.f);
    if (retro) {
        if (retro_dirty) {
            retro_upload_main_statics(cp_loc);
            retro_dirty=false;
        }
        retro_tick_uniforms(program,cp_loc);
    }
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
        /* Fast path: composite (retro FX already fused in when active)
           rendered 720p into scene_fbo; a trivial blit upscales it. */
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glViewport(0,0,display_w,display_h);
        glUseProgram(scene_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,scene_tex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    } else if (retro) {
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glViewport(0,0,display_w,display_h);
        glUseProgram(up_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,retro_tex);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
    if (!eglSwapBuffers(display,target)) return false;
    if (!visible) visible=window ? window->SetOpacity(window,255)==DFB_OK : true;
    return visible;
}

static void display_reset_globals(void) {
    display=EGL_NO_DISPLAY; context=EGL_NO_CONTEXT; target=EGL_NO_SURFACE;
    texture=program=down_prog=blur_prog=0;
    bloom_tex[0]=bloom_tex[1]=bloom_fbo[0]=bloom_fbo[1]=0;
    scene_prog=scene_tex=scene_fbo=0;
    fx_prog=fx_tex=fx_fbo=lut_tex=0;
    retro_tex=retro_fbo=retro2_tex=retro2_fbo=up_prog=rows_tex=0;
    layer=NULL; window=NULL; surface=NULL;
    direct_mode=false; fx_dirty=true; retro_dirty=true;
    fast_mode=false; scene_aw=scene_ah=0;
}

static bool display_teardown(bool release_dfb) {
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
            if (rows_tex) glDeleteTextures(1,&rows_tex);
            if (retro_fbo) glDeleteFramebuffers(1,&retro_fbo);
            if (retro_tex) glDeleteTextures(1,&retro_tex);
            if (retro2_fbo) glDeleteFramebuffers(1,&retro2_fbo);
            if (retro2_tex) glDeleteTextures(1,&retro2_tex);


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
    if (release_dfb) {
        if (dfb) ok &= !dfb->Release(dfb);
        dfb = NULL; dfb_ready = false;
    }
    display_reset_globals();
    return ok;
}

/* Hand the layer back without dropping the DirectFB client: EGL,
   surface, window and layer are released (and the layer goes
   transparent+opacity 0 like display_close) so another process can
   take it, but display_resume() can re-acquire it in-process. */
bool display_release(void) { return display_teardown(false); }
bool display_close(void)   { return display_teardown(true);  }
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
void display_set_retro(const RetroFx *fx) { (void)fx; }
void display_retro_power(void) { }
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
    window=NULL;
    return true;
}
bool display_release(void) { return display_close(); }
bool display_resume(int w,int h,int layer) {
    (void)layer;
    return display_open(w,h,layer);
}
#endif
