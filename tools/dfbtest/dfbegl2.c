// dfbegl2 - minimal GPU test for CHiQ U43H7L (soft-float/softfp build)
// Fullscreen translucent rainbow that scrolls horizontally, GPU only.
// Small readable FPS counter top-left (OSD texture, correct orientation).
// Usage: dfbegl2 [options]   (no args = help; legacy positional args work too)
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

static void usage(FILE*f,const char*p){
    fprintf(f,
"usage: %s [options]\n"
"\n"
"CHiQ U43H7L DirectFB/GLES2 test — translucent animated overlay on the TV.\n"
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
"                          WARNING: bm=4 (BACKSYSTEM) crashes the display stack\n"
"  --coop N, -c N          cooperative level 0-2 (1=EXCLUSIVE, 2=ADMIN)\n"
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
    /* procedural scrolling rainbow, no u_res dependency */
    "    float hue = mod(fc.x*0.25 - u_time*80.0, 360.0);\n"
    "    vec3 rgb = hsv2rgb(hue);\n"
    "    gl_FragColor = vec4(rgb, 0.42);\n"
    "}\n";

static GLuint mkshader(GLenum type,const char*src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char l[512];glGetShaderInfoLog(s,512,NULL,l);fprintf(stderr,"shader: %s\n",l);}
    return s;
}

int main(int argc,char**argv){
    int secs=0,width=0,dlid=DLID_PRIMARY,info=0;
    int parity=-1,buffermode=-1,coop=DLSCL_SHARED;
    int have_parity=0,have_bm=0;

    if(argc==1){usage(stderr,argv[0]);return 1;}

    /* options mode if any dash-arg other than --dfb:* is present */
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
            {"coop",1,0,'c'},{"help",0,0,'h'},{0,0,0,0}};
        opterr=0;
        int c;
        while((c=getopt_long(argc,argv,"ht:w:d:ip:b:c:",lo,NULL))!=-1){
            switch(c){
            case 'h':usage(stdout,argv[0]);return 0;
            case 't':secs=atoi(optarg);break;
            case 'w':width=atoi(optarg);break;
            case 'd':dlid=atoi(optarg);break;
            case 'i':info=1;break;
            case 'p':parity=atoi(optarg);have_parity=1;break;
            case 'b':buffermode=atoi(optarg);have_bm=1;break;
            case 'c':coop=atoi(optarg);break;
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
        /* legacy positional: secs width dlid info parity buffermode coop */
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
    if(dlid<0){ /* enumerate all layers */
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
    if(have_parity){ /* field parity test */
        DFBResult fr=layer->SetFieldParity(layer,parity);
        fprintf(stderr,"field_parity=%d -> %s\n",parity,DirectFBErrorString(fr));
    }
    if(have_bm){ /* buffermode override test */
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
    if(info){ /* info mode: dump layer desc + sources */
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
    /* win->SetStackingClass(win,DWSC_UPPER); */
    win->GetSurface(win,&surf);
    printf("dfb window %dx%d\n",W,H);fflush(stdout);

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
    EGLSurface es=EGL_NO_SURFACE;int si=-1;
    EGLNativeWindowType nw[4]={(EGLNativeWindowType)surf,(EGLNativeWindowType)win,
        (EGLNativeWindowType)dfb,(EGLNativeWindowType)NULL};
    for(int i=0;i<4&&es==EGL_NO_SURFACE;i++){es=eglCreateWindowSurface(dpy,cfg,nw[i],NULL);if(es==EGL_NO_SURFACE)eglGetError();else si=i;}
    if(es==EGL_NO_SURFACE){fprintf(stderr,"no EGL surface\n");goto out;}
    printf("egl dpy idx=%d win idx=%d\n",di,si);fflush(stdout);
    EGLint ctxAtt[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ctxAtt);
    if(ctx==EGL_NO_CONTEXT){fprintf(stderr,"ctx err=%x\n",eglGetError());goto out;}
    if(!eglMakeCurrent(dpy,es,es,ctx)){fprintf(stderr,"makeCurrent err=%x\n",eglGetError());goto out;}
    /* no eglSwapInterval: interval 0 switches EGL to a non-composited
       present path that never reaches the screen on this platform */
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
    glViewport(0,0,vw,vh);

    struct timeval tv0,tv1,tv2;gettimeofday(&tv0,NULL);
    double t0=tv0.tv_sec+tv0.tv_usec*1e-6,fps_t=t0,fps=0,swap_t=0;long fc=0;int frame=0;
    for(;;){
        gettimeofday(&tv1,NULL);
        double now=tv1.tv_sec+tv1.tv_usec*1e-6;
        glUniform1f(u_time,(float)(now-t0));
        glUniform1f(u_fps,(float)fps);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        gettimeofday(&tv2,NULL);
        eglSwapBuffers(dpy,es);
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
    eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroySurface(dpy,es);eglTerminate(dpy);
out:
    if(surf)surf->Release(surf);if(win)win->Release(win);
    if(layer)layer->Release(layer);if(dfb)dfb->Release(dfb);
    return 0;
}
