#include "config.h"
#include "display.h"
#include "oc.h"
#include <signal.h>
#include <stdlib.h>
#include <math.h>
#include <sys/socket.h>
#include <dirent.h>
#include <unistd.h>
#include "launcher.inc"
void pso_panel_cache_flush(void);
int pso_ui_font_height(const Pso *p);
void pso_ui_text_size(const Pso *p,const char *text,int *w,int *h);

/* Font picker (popup 15): index order must match fnames[] in launcher.inc. */
static const char *const font_files[24]={
    "DejaVuSans.ttf","DejaVuSans-Bold.ttf","DejaVuSerif.ttf","DejaVuSansMono.ttf",
    "LiberationSans-Regular.ttf","LiberationSerif-Regular.ttf","LiberationMono-Regular.ttf",
    "Hack-Regular.ttf","Lato-Regular.ttf","Quicksand-Regular.ttf",
    "FreeSans.ttf","FreeSerif.ttf","FreeMono.ttf",
    "NimbusSans-Regular.otf","NimbusRoman-Regular.otf","NimbusMonoPS-Regular.otf",
    "Cantarell-VF.otf","Amiga-Regular.ttf","3270-Regular.ttf","C-64-Regular.ttf",
    "Oxanium-Variable.ttf","Rajdhani-Regular.ttf","ShareTechMono-Regular.ttf",
    "Unifont-18.0.02.otf"};

static Session session;
static int launch=-1;
static volatile sig_atomic_t quit;
static Pso *ui;
static bool bench;
static Uint64 bench_freq;

static void stop_menu(int sig) { quit=sig; }

#ifdef PSO_TV
/* Read an instantaneous value from a /home/chiq/bin helper (tvtemp,
   tvfreq). popen costs a fork+exec ~0.5 Hz — invisible next to the
   frame budget. */
static int tv_probe(const char *bin) {
    char cmd[96], buf[32];
    snprintf(cmd,sizeof cmd,"/home/chiq/bin/%s",bin);
    FILE *f=popen(cmd,"r");
    if (!f) return -1;
    int v=-1;
    if (fgets(buf,sizeof buf,f)) v=atoi(buf);
    pclose(f);
    return v;
}
#endif

static bool timing;
static Uint64 t0;
static void lap(const char *tag) {
    if (timing) fprintf(stderr,"PSO-T %s %llu ms\n",tag,
        (unsigned long long)((SDL_GetPerformanceCounter()-t0)*1000/SDL_GetPerformanceFrequency()));
}

static const char *launcher_open(Launcher *s,int index) {
    (void)s;
    if (index<0 || index>=app_count) return "Empty slot";
    json_t *a=lookup_app(&session,apps[index].id);
    if (!a || !trusted_binary(apps[index].command) ||
        (*field(a,"requires") && access(field(a,"requires"),F_OK))) return "Application unavailable";
    launch=index;
    return "Closing menu";
}

static void registry(void) {
    json_t *a;
    size_t i;
    json_array_foreach(session.apps,i,a) {
        if (!json_is_true(json_object_get(a,"enabled"))) continue;
        TvApp *entry=&apps[app_count++];
        strcpy(entry->id,field(a,"id"));
        strcpy(entry->name,field(a,"name"));
        strcpy(entry->desc,field(a,"description"));
        strcpy(entry->command,field(a,"executable"));
        strcpy(entry->icon,field(a,"icon"));
        entry->position=json_integer_value(json_object_get(a,"position"));
    }
    app_registry_refresh();
    registry_pages=app_min_pages(apps,app_count);
    manager.writable=false;
}

static const char *app_id(int index) {
    return index>=0 && index<app_count?apps[index].id:"";
}

static bool tv_settings_save(const Launcher *s) {
    json_t *obj=json_object();
    if (!obj) return false;
#define SAVE(k,v) if (json_object_set_new(obj,#k,json_integer(v))) goto failed
    SAVE(page,s->page);
    SAVE(grid_page,s->grid_page);
    SAVE(cell,s->apps.selected);
    SAVE(favorite,s->favorites.selected);
    SAVE(focus,s->popup?0:pso_focus_index(ui));
    SAVE(theme,s->theme);
    SAVE(language,s->language);
    SAVE(rate,s->rate);
    SAVE(opacity,s->opacity);
    SAVE(ratio,s->opacity_ratio);
    SAVE(cyber,s->cyber_on);
    SAVE(grid,s->grid);
    SAVE(glyphs,s->glyphs);
    SAVE(alpha,s->cyber_alpha);
    SAVE(bloom,s->bloom);
    SAVE(lines,s->lines);
    SAVE(barrel,s->barrel);
    SAVE(scan_amt,s->scan_amt);
    SAVE(fps_counter,s->fps_counter);
    SAVE(bloom_on,s->bloom_on);
    SAVE(scan_on,s->scan_on);
    SAVE(render_fast,s->render_fast);
    SAVE(panel_gap,s->panel_gap);
    SAVE(gamma,s->gamma);
    SAVE(display_path,s->display_path);
    SAVE(gamma_on,s->gamma_on);
    SAVE(keyboard,s->keyboard_mode);
    SAVE(font_sel,s->font_sel);
    SAVE(crt,s->crt);
    for (int i=0;i<7;i++) {
        char key[8];
        snprintf(key,sizeof key,"rx%d",i);
        if (json_object_set_new(obj,key,json_integer(s->retro_lvl[i]))) goto failed;
        snprintf(key,sizeof key,"ron%d",i);
        if (json_object_set_new(obj,key,json_integer(s->retro_on[i]))) goto failed;
        snprintf(key,sizeof key,"rh%d",i);
        if (json_object_set_new(obj,key,json_integer(s->retro_hold[i]))) goto failed;
    }
    if (json_object_set_new(obj,"rgm",json_integer(s->retro_glow_mode)) ||
        json_object_set_new(obj,"rgs",json_integer(s->retro_glow_sp)) ||
        json_object_set_new(obj,"rgw",json_integer(s->retro_glow_w)) ||
        json_object_set_new(obj,"rdr",json_integer(s->retro_do_rate)) ||
        json_object_set_new(obj,"rdd",json_integer(s->retro_do_den)) ||
        json_object_set_new(obj,"rdp",json_integer(s->retro_do_dep)) ||
        json_object_set_new(obj,"rdf",json_integer(s->retro_do_fade))) goto failed;
#undef SAVE
    int selection=app_at(s->grid_page*TV_CELLS+s->apps.selected+1);
    if (json_object_set_new(obj,"selected",json_string(app_id(selection))) ||
        json_object_set_new(obj,"favorites",json_pack("[s,s,s]",app_id(s->slots[0]),
            app_id(s->slots[1]),app_id(s->slots[2])))) goto failed;
    bool ok=atomic_save(obj,session.state);
    json_decref(obj);
    return ok;
failed:
    json_decref(obj);
    return false;
}

static int bounded(json_t *obj,const char *key,int lo,int hi,int fallback) {
    json_t *v=json_object_get(obj,key);
    json_int_t n=json_integer_value(v);
    return json_is_integer(v) && n>=lo && n<=hi?(int)n:fallback;
}

static bool restore(Launcher *s,bool navigation) {
    json_t *obj=json_load_file(session.state,JSON_REJECT_DUPLICATES,NULL);
    if (!json_is_object(obj)) { json_decref(obj); return false; }
    s->theme=bounded(obj,"theme",0,14,s->theme);
    s->language=bounded(obj,"language",0,TV_LANG_COUNT-1,s->language);
    s->rate=bounded(obj,"rate",0,2,s->rate);
    s->opacity=bounded(obj,"opacity",0,100,s->opacity);
    s->opacity_ratio=bounded(obj,"ratio",20,50,20);
    s->cyber_on=bounded(obj,"cyber",0,1,s->cyber_on);
    s->grid=bounded(obj,"grid",0,1,1);
    s->glyphs=bounded(obj,"glyphs",0,1,1);
    s->cyber_alpha=bounded(obj,"alpha",0,100,25);
    s->bloom=bounded(obj,"bloom",0,100,s->bloom);
    s->lines=bounded(obj,"lines",0,10,s->lines);
    s->barrel=bounded(obj,"barrel",0,1,s->barrel);
    s->scan_amt=bounded(obj,"scan_amt",0,100,s->scan_amt);
    s->fps_counter=bounded(obj,"fps_counter",0,1,s->fps_counter);
    s->bloom_on=bounded(obj,"bloom_on",0,1,s->bloom_on);
    s->scan_on=bounded(obj,"scan_on",0,1,s->scan_on);
    s->render_fast=bounded(obj,"render_fast",0,2,s->render_fast);
    s->panel_gap=bounded(obj,"panel_gap",0,200,s->panel_gap);
    s->gamma=bounded(obj,"gamma",50,200,s->gamma);
    s->display_path=bounded(obj,"display_path",0,1,s->display_path);
    s->gamma_on=bounded(obj,"gamma_on",0,1,s->gamma_on);
    s->keyboard_mode=bounded(obj,"keyboard",0,2,0);
    s->font_sel=bounded(obj,"font_sel",0,23,s->font_sel);
    s->crt=bounded(obj,"crt",0,1,s->crt);
    for (int i=0;i<7;i++) {
        char key[8];
        snprintf(key,sizeof key,"rx%d",i);
        s->retro_lvl[i]=bounded(obj,key,0,100,s->retro_lvl[i]);
        snprintf(key,sizeof key,"ron%d",i);
        s->retro_on[i]=bounded(obj,key,0,1,s->retro_on[i]);
        snprintf(key,sizeof key,"rh%d",i);
        s->retro_hold[i]=bounded(obj,key,0,2000,s->retro_hold[i]);
    }
    s->retro_glow_mode=bounded(obj,"rgm",0,2,s->retro_glow_mode);
    s->retro_glow_sp=bounded(obj,"rgs",0,100,s->retro_glow_sp);
    s->retro_glow_w=bounded(obj,"rgw",0,100,s->retro_glow_w);
    s->retro_do_rate=bounded(obj,"rdr",0,100,s->retro_do_rate);
    s->retro_do_den=bounded(obj,"rdd",0,100,s->retro_do_den);
    s->retro_do_dep=bounded(obj,"rdp",0,100,s->retro_do_dep);
    s->retro_do_fade=bounded(obj,"rdf",0,100,s->retro_do_fade);
    for (int i=0;i<3;i++) {
        const char *id=json_string_value(json_array_get(json_object_get(obj,"favorites"),i));
        s->slots[i]=id?app_find(id):-1;
    }
    if (navigation) {
        s->page=bounded(obj,"page",0,2,0);
        s->grid_page=bounded(obj,"grid_page",0,registry_pages-1,0);
        s->favorites.selected=bounded(obj,"favorite",0,2,0);
        s->apps.selected=bounded(obj,"cell",0,TV_CELLS-1,0);
        int focus=bounded(obj,"focus",0,127,5);
        const char *id=field(obj,"selected");
        int idx=id?app_find(id):-1;
        if (idx>=0 && s->page==0 && focus>=5) {
            s->grid_page=(apps[idx].position-1)/TV_CELLS;
            s->apps.selected=(apps[idx].position-1)%TV_CELLS;
            focus=5+s->apps.selected;
        }
        pso_focus_set(ui,focus);
    }
    json_decref(obj);
    return true;
}

static bool tv_settings_load(Launcher *s) { return restore(s,false); }

/* Consume at most one action per frame. Never infer key-up from polling
   intervals, and never auto-repeat OK or BACK across window transitions. */
static void key(Launcher *s,int code,int value) {
    static int held;
    static Uint32 next;
    Uint32 now=SDL_GetTicks();
    if (!value) { if (held==code) held=0; return; }
    if (value==2) {
        if (held!=code || (Sint32)(now-next)<0) return;
        next=now+session.interval;
    } else {
        held=code;
        next=now+session.delay;
    }
    switch (code) {
        case 103: pso_action(ui,PSO_UP); return;
        case 108: pso_action(ui,PSO_DOWN); return;
        case 105: pso_action(ui,PSO_LEFT); return;
        case 106: pso_action(ui,PSO_RIGHT); return;
    }
    if (value!=1) return;
    if (code==174) quit=1;
    else if (code==28) pso_action(ui,PSO_OK);
    else if (code==158) {
        if (!s->page && !s->popup && !s->moving) quit=1;
        else pso_action(ui,PSO_BACK);
    } else if (code==session.options && !s->popup && (s->page==0 || s->page==2))
        open_context(s,s->page==0?s->apps.selected:s->favorites.selected);
}

static bool message(int fd,const char *msg) {
    return fd<0 || send(fd,msg,strlen(msg),MSG_NOSIGNAL)==(ssize_t)strlen(msg);
}

int main(int argc,char **argv) {
    t0=SDL_GetPerformanceCounter();
    timing=true;
    lap("start");
    if (argc!=2 || !read_config(&session,argv[1]) || !session.enabled) return 2;
    int fd=getenv("PSO_FD")?atoi(getenv("PSO_FD")):-1;
#ifdef PSO_TV
    if (fd<3) return 2;
    SDL_setenv("SDL_VIDEODRIVER","dummy",1);
    /* Single instance: a second launch kills the stale one so repeated
       opens never stack up holding the DFB layer. Wait until they are
       really gone before touching DirectFB. */
    {
        pid_t self=getpid();
        for (int round=0;round<50;round++) {
            bool alive=false;
            DIR *dir=opendir("/proc");
            if (!dir) break;
            struct dirent *de;
            while ((de=readdir(dir))) {
                if (de->d_name[0]<'1'||de->d_name[0]>'9') continue;
                pid_t pid=(pid_t)atoi(de->d_name);
                if (pid==(pid_t)self) continue;
                char p[64],comm[32]={0};
                snprintf(p,sizeof p,"/proc/%d/comm",pid);
                FILE *f=fopen(p,"r");
                if (!f) continue;
                bool match=fgets(comm,sizeof comm,f)&&!strncmp(comm,"pso-menu",8);
                fclose(f);
                if (match) {
                    alive=true;
                    if (round==0) kill(pid,SIGTERM);
                }
            }
            closedir(dir);
            if (!alive) break;
            usleep(50000);
        }
    }
#endif
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS,"1");
    signal(SIGTERM,stop_menu);
    signal(SIGINT,stop_menu);
    char path[1024],font[1024];
    snprintf(path,sizeof path,"%s/presets/sweetspot.conf",session.assets);
    PsoConfig preset;
    if (!pso_config_load_path(path,&preset)) { perror(path); return 2; }
    snprintf(path,sizeof path,"%s/assets/pso-glyph-reference-0948.bmp",session.assets);
    SDL_setenv("PSO_GLYPH_ATLAS",path,1);
    registry();
    oc_init();
    oc_install_handlers();
    tv_catalogs_load(session.assets);
    float rs=session.scale>0?session.scale/100.f:1.f;
    const char *rs_env=getenv("PSO_RENDER_SCALE");
    if (rs_env) rs=strtof(rs_env,NULL);
    if (rs<0.25f||rs>1.f||!isfinite(rs)) rs=1.f;
    volatile int h=(int)lroundf(session.height*rs);
    h&=~1;
    if (h<180) h=180;
    int w=h*16/9;
    w&=~1;
    int result=1;
    SDL_Surface *surface=NULL;
    SDL_Renderer *renderer=NULL;
    SDL_Texture *icons[N]={0};
    PsoCyber *cyber=NULL;
    PsoInput input;
    pso_input_init(&input,NULL);
    Launcher s={.theme=session.theme,.language=session.language,.opacity=session.opacity,
        .rate=session.rate==60?2:session.rate==30?1:0,.grid=true,.glyphs=true,
        .previous_app=-1,.slots={-1,-1,-1},.context_slot=-1,.cyber_on=session.cyber,
        .alpha_available=session.transparent,.opacity_ratio=20,.cyber_alpha=25,
        .bloom=(int)lroundf(fminf(fmaxf(session.crt_bloom,0.f),1.f)*100.f),
        .barrel=true,.lines=preset.thickness>10?10:(preset.thickness<0?0:preset.thickness),
        .scan_amt=(int)lroundf(fminf(fmaxf(session.crt_scan,0.f),1.f)*100.f),
        .fps_counter=false,.bloom_on=true,.scan_on=true,.render_fast=0,
        .panel_gap=100,.gamma=100,.display_path=0,.gamma_on=true,.crt=true,
        .bindings=&input.bindings};
    for (int i=0;i<7;i++) { s.retro_lvl[i]=50;s.retro_hold[i]=0; }
    s.retro_hold[4]=500; /* sync pattern hold, ms */
    s.retro_glow_mode=2;s.retro_glow_sp=50;s.retro_glow_w=50;
    s.retro_do_rate=21;s.retro_do_den=15;s.retro_do_dep=80;s.retro_do_fade=30;
    lap("config+registry");
    tv_settings_load(&s);
    snprintf(font,sizeof font,"%s/assets/fonts/%s",session.assets,font_files[s.font_sel]);
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)) goto done;
    SDL_ClearError();
    if (!display_open(w,h,s.display_path?0:1)) { fprintf(stderr,"PSO display open failed\n"); goto done; }
    lap("display_open");
    float scan=session.crt?0.85f:0.f;
    float vig=scan*0.5f;
    float lines=(float)(h>1?h/3:1);
    float curve=session.crt?0.35f:0.f;
    float fringe=session.crt?0.03f:0.f;
    if (session.crt_scan>0.f)   scan=session.crt_scan;
    if (session.crt_vig>0.f)    vig=session.crt_vig;
    if (session.crt_lines>1.f)  lines=session.crt_lines;
    if (session.crt_curve>0.f)  curve=session.crt_curve;
    if (session.crt_fringe>0.f) fringe=session.crt_fringe;
    float bloom=session.crt_bloom;
    const char *scan_env=getenv("PSO_SCAN");
    if (scan_env) scan=strtof(scan_env,NULL);
    if (scan<0.f||scan>1.f||!isfinite(scan)) scan=0.f;
    if (vig<0.f||vig>1.f||!isfinite(vig)) vig=0.f;
    if (lines<1.f||lines>4096.f||!isfinite(lines)) lines=1.f;
    if (curve<0.f||curve>2.f||!isfinite(curve)) curve=0.f;
    if (fringe<0.f||fringe>0.2f||!isfinite(fringe)) fringe=0.f;
    if (bloom<0.f||bloom>1.f||!isfinite(bloom)) bloom=0.f;
    display_effects(s.crt&&s.scan_on?s.scan_amt/100.f:0.f,
        s.crt?vig:0.f,lines,s.crt&&s.barrel?curve:0.f,
        s.crt?fringe:0.f,s.bloom_on?s.bloom/100.f:0.f);
    display_set_warp(preset.warp_x/10000.f,preset.warp_y/10000.f,preset.corner/10000.f);
    signal(SIGTERM,stop_menu);
#ifdef PSO_TV
    renderer=pso_gl_renderer_create(w,h);
    if (!renderer || SDL_RenderSetLogicalSize(renderer,W,H)) goto done;
#else
    surface=SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_RGBA32);
    if (!surface) goto done;
    SDL_SetSurfaceBlendMode(surface,SDL_BLENDMODE_NONE);
    renderer=SDL_CreateSoftwareRenderer(surface);
    if (!renderer || SDL_RenderSetLogicalSize(renderer,W,H)) goto done;
#endif
    ui=pso_create(renderer,font,PSO_SS_FONT_SIZE);
    lap("pso_create");
    if (!ui || !reload_icons(renderer,session.assets,icons)) goto done;
    lap("icons");
    PsoTheme initial,theme;
    pso_get_theme(ui,&initial);
    initial.fill=(SDL_Color){preset.red,preset.green,preset.blue,255};
    pso_panel_material(ui,(PsoPanelMaterial){preset.thickness,preset.gap,preset.contrast,preset.gradient,preset.radius});
    pso_frame_material(ui,(PsoFrameMaterial){preset.frame_style,preset.frame_width,preset.frame_shadow_depth,preset.frame_shadow,preset.frame_highlight});
    pso_crt(ui,(PsoCrt){0});
    pso_focus_set(ui,5);
    restore(&s,true);
    lap("restore");
    int language=-1,color=-1;
    bool ready=false;
    unsigned frames=0;
    Uint64 fps_window=SDL_GetPerformanceCounter();
    unsigned fps_count=0,fps_value=0,fps_ms=0;
    double ms_acc=0;
    Uint32 started=SDL_GetTicks();
    bench=getenv("PSO_BENCH")!=NULL;
    bench_freq=SDL_GetPerformanceFrequency();
    while (!quit && launch<0) {
        Uint32 start=SDL_GetTicks();
        Uint64 iter0=SDL_GetPerformanceCounter();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type==SDL_QUIT) quit=1;
#ifndef PSO_TV
            if (e.type==SDL_KEYDOWN || e.type==SDL_KEYUP) {
                SDL_Keycode k=e.key.keysym.sym;
                int c=k==SDLK_RETURN?28:k==SDLK_ESCAPE?158:k==SDLK_UP?103:k==SDLK_DOWN?108:
                    k==SDLK_LEFT?105:k==SDLK_RIGHT?106:k==SDLK_F4?session.options:0;
                if (c) key(&s,c,e.type==SDL_KEYUP?0:e.key.repeat?2:1);
            }
#endif
        }
        if (ready && fd>=0) {
            char buf[64];
            ssize_t n=recv(fd,buf,sizeof buf-1,MSG_DONTWAIT);
            if (!n || (n<0 && errno!=EAGAIN && errno!=EINTR)) goto done;
            if (n>0) {
                buf[n]=0;
                int c,v;
                if (sscanf(buf,"%d %d",&c,&v)==2) key(&s,c,v);
            }
        }
        if (quit) break;
        if (language!=s.language) {
            language=s.language;
            tv_language_set(language);
            snprintf(path,sizeof path,"%s/assets/fonts/Unifont-18.0.02.otf",session.assets);
            if (!pso_set_font_path(ui,language>=7?path:font)) goto done;
            for (int i=0;i<app_count;i++) {
                translated_names[i]=tv_tr(names[i]);
                translated_descriptions[i]=tv_tr(descriptions[i]);
            }
            for (int i=0;i<15;i++) translated_themes[i]=tv_tr(theme_names[i]);
        }
        if (color!=s.theme) {
            color=s.theme;
            theme=initial;
            snprintf(path,sizeof path,"%s/%s",session.assets,theme_paths[color]);
            if (color && !pso_theme_load_file(path,&theme)) goto done;
        }
        pso_theme(ui,theme);
        if (s.cyber_on) {
            if (!cyber) cyber=pso_cyber_create(renderer,font);
            if (!cyber) goto done;
            PsoCyberPalette palette=pso_ss_cyber_palettes[color];
            if (s.alpha_available) palette.background.a=s.cyber_alpha*255/100;
            pso_cyber_palette(cyber,&palette);
            pso_cyber_configure(cyber,&preset.cyber);
            if (!pso_cyber_render_layers(cyber,start/1000.,PSO_CYBER_LAYER_CLEAR|
                (s.grid?PSO_CYBER_LAYER_GRID:0)|(s.glyphs?PSO_CYBER_LAYER_GLYPHS:0))) goto done;
            if (frames==0) lap("cyber_first");
        } else {
            SDL_SetRenderDrawColor(renderer,0,0,0,s.alpha_available?0:255);
            SDL_RenderClear(renderer);
        }
        static int lines_shown=-1,gap_shown=-1,scan_shown=-1,scan_on_shown=-1,gamma_shown=-1,gamma_on_shown=-1,crt_shown=-1,crt_fx_shown=-1,crt_barrel_shown=-1;
        if (s.lines!=lines_shown||s.panel_gap!=gap_shown) {
            lines_shown=s.lines;gap_shown=s.panel_gap;
            pso_panel_material(ui,(PsoPanelMaterial){s.lines,s.panel_gap,preset.contrast,preset.gradient,preset.radius});
        }
        if (s.gamma!=gamma_shown||s.gamma_on!=gamma_on_shown) {
            gamma_shown=s.gamma;gamma_on_shown=s.gamma_on;
            display_set_gamma(s.gamma_on?s.gamma/100.f:1.f);
        }
        if (s.scan_amt!=scan_shown||s.scan_on!=scan_on_shown||s.crt!=crt_shown) {
            scan_shown=s.scan_amt;scan_on_shown=s.scan_on;crt_shown=s.crt;
            display_set_scan(s.crt&&s.scan_on?s.scan_amt/100.f:0.f);
        }
        Uint64 draw0=SDL_GetPerformanceCounter();
        draw(ui,&s,renderer,icons,start/1000.);
        if (s.fps_counter) {
            char lf[24],rt[24];
            static const char *const rlab[3]={"1080p","900p","720p"};
            int ri=s.render_fast<0?0:s.render_fast>2?2:s.render_fast;
            snprintf(lf,sizeof lf,"%s %u FPS",rlab[ri],fps_value);
            snprintf(rt,sizeof rt,"%ums %c",fps_ms,display_is_direct()?'F':'W');
            int tw1=0,th=0,tw2=0;
            /* Fixed box sized from the font itself: worst-case widths of
               each group, so digit changes never resize or move it. */
            pso_ui_text_size(ui,"1080p 999 FPS",&tw1,&th);
            pso_ui_text_size(ui,"999ms F",&tw2,NULL);
            int bh=th+18;if(bh<44)bh=44;if(bh>64)bh=64;
            int pad=16,gap=14;
            int bw=tw1+tw2+pad*2+gap;if(bw<96)bw=96;
            SDL_Rect fb_box={1900-bw,16,bw,bh};
            pso_panel_light(ui,fb_box,NULL);
            SDL_Rect lz={fb_box.x+pad,fb_box.y,tw1+gap,bh};
            SDL_Rect rz={fb_box.x+bw-pad-tw2,fb_box.y,tw2,bh};
            pso_text_ellipsis(ui,lz,lf,PSO_TEXT_LEFT);
            pso_text_ellipsis(ui,rz,rt,PSO_TEXT_RIGHT);
#ifdef PSO_TV
            static Uint32 stat_ms; static char sb[24]="--";
            if (!stat_ms || start-stat_ms>=2000) {
                stat_ms=start;
                int t=tv_probe("tvtemp"),fq=tv_probe("tvfreq"),g=tv_probe("tvgpu");
                if (t>=0&&fq>0) {
                    if (g>0) snprintf(sb,sizeof sb,"%d° %d.%dGHz %dMHz",t,fq/1000,fq%1000/100,g);
                    else snprintf(sb,sizeof sb,"%d° %d.%dGHz",t,fq/1000,fq%1000/100);
                } else snprintf(sb,sizeof sb,"--");
            }
            int stw=0,sth=0;
            pso_ui_text_size(ui,sb,&stw,&sth);
            int sbh=sth+18;if(sbh<44)sbh=44;if(sbh>64)sbh=64;
            int sbw=stw+36;if(sbw<96)sbw=96;if(sbw>560)sbw=560;
            SDL_Rect sb_box={fb_box.x-20-sbw,16,sbw,sbh};
            if (sb_box.x<8) { sb_box.w+=sb_box.x-8; sb_box.x=8; }
            pso_panel_light(ui,sb_box,NULL);
            pso_text_ellipsis(ui,sb_box,sb,PSO_TEXT_CENTER);
#endif
        }
        Uint64 draw1=SDL_GetPerformanceCounter();
        SDL_RenderPresent(renderer);
        Uint64 present1=SDL_GetPerformanceCounter();
        if (s.crt!=crt_fx_shown) {
            /* vig/fringe/lines only exist in display_effects (no live
               setters), so a crt toggle re-bakes the whole FX map; the
               scan/bloom/curve setters below re-apply their gated parts. */
            crt_fx_shown=s.crt;
            display_effects(s.crt&&s.scan_on?s.scan_amt/100.f:0.f,
                s.crt?vig:0.f,lines,s.crt&&s.barrel?curve:0.f,
                s.crt?fringe:0.f,s.bloom_on?s.bloom/100.f:0.f);
        }
        static int bloom_shown=-1,bloom_on_shown=-1,barrel_shown=-1;
        if (s.bloom!=bloom_shown||s.bloom_on!=bloom_on_shown) {
            bloom_shown=s.bloom;bloom_on_shown=s.bloom_on;
            display_set_bloom(s.bloom_on?s.bloom/100.f:0.f);
        }
        if (s.barrel!=barrel_shown||s.crt!=crt_barrel_shown) {
            barrel_shown=s.barrel;crt_barrel_shown=s.crt;
            display_set_curve(s.crt&&s.barrel?curve:0.f);
        }
        static int fast_shown=-1;
        if (s.render_fast!=fast_shown) {
            fast_shown=s.render_fast;
            display_set_fast(s.render_fast);
        }
        /* Retro FX: popup 14 order — 0 ambient 1 flicker 2 glow
           3 dropout 4 sync 5 jitter 6 ghost. All zero when toggles
           are off. */
        static RetroFx retro_shown;static int retro_valid=0;
        RetroFx rx={0};
#define RXLEV(i) (s.retro_on[i]?s.retro_lvl[i]/100.f:0.f)
        rx.ambient=RXLEV(0);
        rx.flicker=RXLEV(1);rx.flicker_rate=7;
        rx.glow=RXLEV(2);
        rx.glow_speed=0.1f+s.retro_glow_sp/100.f*1.9f;
        rx.glow_width=s.retro_glow_w/100.f*0.12f;
        rx.glow_mode=(float)s.retro_glow_mode;
        rx.dropout=RXLEV(3);
        rx.dropout_rate=0.1f+s.retro_do_rate/100.f*1.9f;
        rx.dropout_density=s.retro_do_den/100.f;
        rx.dropout_depth=s.retro_do_dep/100.f;
        rx.dropout_fade=s.retro_do_fade/100.f;
        rx.sync=RXLEV(4);rx.sync_rate=0.5f;rx.sync_px=6;
        rx.sync_ms=s.retro_hold[4]>0?s.retro_hold[4]:0;
        rx.jitter=RXLEV(5);rx.jitter_ms=60;rx.jitter_rate=10;
        rx.ghost=RXLEV(6);rx.ghost_px=6;
#undef RXLEV
        if (!retro_valid||memcmp(&rx,&retro_shown,sizeof rx)) {
            retro_shown=rx;retro_valid=1;
            display_set_retro(&rx);
        }
        static int font_shown=-1;
        int font_want=s.language>=7?23:s.font_sel; /* 23 = Unifont (CJK) */
        if (font_want!=font_shown) {
            font_shown=font_want;
            snprintf(path,sizeof path,"%s/assets/fonts/%s",
                session.assets,font_files[font_want]);
            pso_set_font_path(ui,path);
        }
#ifdef PSO_TV
        if (!display_frame_gl(pso_gl_canvas_texture(renderer),w,h)) goto done;
#else
        if (!display_frame(surface)) goto done;
#endif
        Uint64 frame1=SDL_GetPerformanceCounter();
        frames++;
        fps_count++;
        ms_acc+=(double)(frame1-iter0)*1000.0/bench_freq;
        Uint64 fps_now=SDL_GetPerformanceCounter();
        if (fps_now-fps_window>=bench_freq/2) {
            fps_value=(unsigned)((double)fps_count*bench_freq/(fps_now-fps_window)+0.5);
            fps_ms=(unsigned)(ms_acc/fps_count+0.5);
            fps_window=fps_now;fps_count=0;ms_acc=0;
        }
        if (bench) fprintf(stderr,"frame %u input=%lld draw=%lld present=%lld display=%lld total=%lld\n",
            frames,
            (long long)((draw0-iter0)*1000000/bench_freq),
            (long long)((draw1-draw0)*1000000/bench_freq),
            (long long)((present1-draw1)*1000000/bench_freq),
            (long long)((frame1-present1)*1000000/bench_freq),
            (long long)((frame1-iter0)*1000000/bench_freq));
        if (!ready && !message(fd,"READY")) goto done;
        if (!ready) lap("ready");
        ready=true;
        double elapsed=(double)(SDL_GetPerformanceCounter()-iter0)/bench_freq;
        double remaining=1.0/fps_values[s.rate]-elapsed;
        if (remaining>0) SDL_Delay((Uint32)(remaining*1000.0));
    }
    fprintf(stderr,"PSO presented %u frames in %u ms\n",frames,SDL_GetTicks()-started);
    if (!tv_settings_save(&s)) { fprintf(stderr,"Session save failed\n"); goto done; }
    result=0;
done:
    oc_exit(); /* restores stock unless "keep after exit" hold flag set */
    if (result) fprintf(stderr,"PSO initialization or frame failed: %s\n",SDL_GetError());
    for (int i=0;i<app_count;i++) SDL_DestroyTexture(icons[i]);
    if (cyber) pso_cyber_destroy(cyber);
    if (ui) pso_destroy(ui);
    pso_panel_cache_flush();
    if (renderer) SDL_DestroyRenderer(renderer);
    if (surface) SDL_FreeSurface(surface);
    if (!display_close()) result=1;
    SDL_Quit();
    if (!result && !quit && launch>=0) {
        snprintf(path,sizeof path,"RUN %s",apps[launch].id);
        if (fd<0 || !message(fd,path)) result=1;
    }
    json_decref(session.root);
    return result;
}
