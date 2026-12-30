#include "config.h"
#include "display.h"
#include "oc.h"
#include <signal.h>
#include <stdlib.h>
#include <math.h>
#include <sys/socket.h>
#include "launcher.inc"
void pso_panel_cache_flush(void);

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
    s->render_fast=bounded(obj,"render_fast",0,1,s->render_fast);
    s->panel_gap=bounded(obj,"panel_gap",0,200,s->panel_gap);
    s->gamma=bounded(obj,"gamma",50,200,s->gamma);
    s->display_path=bounded(obj,"display_path",0,1,s->display_path);
    s->gamma_on=bounded(obj,"gamma_on",0,1,s->gamma_on);
    s->keyboard_mode=bounded(obj,"keyboard",0,2,0);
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
#endif
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS,"1");
    signal(SIGTERM,stop_menu);
    signal(SIGINT,stop_menu);
    char path[1024],font[1024];
    snprintf(path,sizeof path,"%s/presets/sweetspot.conf",session.assets);
    PsoConfig preset;
    if (!pso_config_load_path(path,&preset)) { perror(path); return 2; }
    snprintf(font,sizeof font,"%s/assets/fonts/Rajdhani-Regular.ttf",session.assets);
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
    int h=(int)lroundf(session.height*rs);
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
        .panel_gap=100,.gamma=100,.display_path=0,.gamma_on=true,
        .bindings=&input.bindings};
    lap("config+registry");
    tv_settings_load(&s);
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
    display_effects(scan,vig,lines,curve,fringe,bloom);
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
    unsigned fps_count=0,fps_value=0;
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
        static int lines_shown=-1,gap_shown=-1,scan_shown=-1,scan_on_shown=-1,gamma_shown=-1,gamma_on_shown=-1;
        if (s.lines!=lines_shown||s.panel_gap!=gap_shown) {
            lines_shown=s.lines;gap_shown=s.panel_gap;
            pso_panel_material(ui,(PsoPanelMaterial){s.lines,s.panel_gap,preset.contrast,preset.gradient,preset.radius});
        }
        if (s.gamma!=gamma_shown||s.gamma_on!=gamma_on_shown) {
            gamma_shown=s.gamma;gamma_on_shown=s.gamma_on;
            display_set_gamma(s.gamma_on?s.gamma/100.f:1.f);
        }
        if (s.scan_amt!=scan_shown||s.scan_on!=scan_on_shown) {
            scan_shown=s.scan_amt;scan_on_shown=s.scan_on;
            display_set_scan(s.scan_on?s.scan_amt/100.f:0.f);
        }
        Uint64 draw0=SDL_GetPerformanceCounter();
        draw(ui,&s,renderer,icons,start/1000.);
        if (s.fps_counter) {
            char fb[24];
            snprintf(fb,sizeof fb,"%u FPS %c",fps_value,display_is_direct()?'F':'W');
            pso_panel_light(ui,(SDL_Rect){1740,16,160,48},NULL);
            pso_text_aligned(ui,(SDL_Rect){1740,16,160,48},fb,PSO_TEXT_CENTER);
#ifdef PSO_TV
            static Uint32 stat_ms; static char sb[24]="--";
            if (!stat_ms || start-stat_ms>=2000) {
                stat_ms=start;
                int t=tv_probe("tvtemp"),fq=tv_probe("tvfreq"),g=tv_probe("tvgpu");
                if (t>=0&&fq>0) {
                    if (g>0) snprintf(sb,sizeof sb,"%d° %d.%dG %dM",t,fq/1000,fq%1000/100,g);
                    else snprintf(sb,sizeof sb,"%d° %d.%dG",t,fq/1000,fq%1000/100);
                } else snprintf(sb,sizeof sb,"--");
            }
            pso_panel_light(ui,(SDL_Rect){1500,16,220,48},NULL);
            pso_text_aligned(ui,(SDL_Rect){1500,16,220,48},sb,PSO_TEXT_CENTER);
#endif
        }
        Uint64 draw1=SDL_GetPerformanceCounter();
        SDL_RenderPresent(renderer);
        Uint64 present1=SDL_GetPerformanceCounter();
        static int bloom_shown=-1,bloom_on_shown=-1,barrel_shown=-1;
        if (s.bloom!=bloom_shown||s.bloom_on!=bloom_on_shown) {
            bloom_shown=s.bloom;bloom_on_shown=s.bloom_on;
            display_set_bloom(s.bloom_on?s.bloom/100.f:0.f);
        }
        if (s.barrel!=barrel_shown) {
            barrel_shown=s.barrel;
            display_set_curve(s.barrel?curve:0.f);
        }
        static int fast_shown=-1;
        if (s.render_fast!=fast_shown) {
            fast_shown=s.render_fast;
            display_set_fast(s.render_fast);
        }
#ifdef PSO_TV
        if (!display_frame_gl(pso_gl_canvas_texture(renderer),w,h)) goto done;
#else
        if (!display_frame(surface)) goto done;
#endif
        Uint64 frame1=SDL_GetPerformanceCounter();
        frames++;
        fps_count++;
        Uint64 fps_now=SDL_GetPerformanceCounter();
        if (fps_now-fps_window>=bench_freq/2) {
            fps_value=(unsigned)((double)fps_count*bench_freq/(fps_now-fps_window)+0.5);
            fps_window=fps_now;fps_count=0;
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
