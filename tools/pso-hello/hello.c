/* pso-hello — minimal PSO-style graphical app, calqued on pso-menu.
 *
 * Purpose: isolate the display path. Same sources as the menu
 * (tools/pso-menu/display.c + glrenderer.c compiled directly, no
 * copies), same init order, same 1920x1080 canvas, same footer style.
 * No video, no effects: plain clear + panels + text, optional
 * transparency via session.json "transparent".
 *
 * Remote (PSO_FD "code value" packets):
 *   28 OK / 158 BACK / 398 RED / 399 GREEN  -> exit cleanly
 *
 * The animated box proves live rendering; if the screen is frozen or
 * garbage, the problem is in the shared display path, not in app code.
 */
#define _GNU_SOURCE
#include <SDL.h>
#include <jansson.h>
#include <psomenu.h>
#include <pso_theme_file.h>
#include <pso_config.h>
#include <pso_input.h>
#include <pso_control_icons.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "presets/sweetspot_ui.h"
#include "display.h"
#ifdef PSO_TV
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#endif

void pso_panel_cache_flush(void);

#define W 1920
#define H 1080
#define MENU_SESSION "/home/chiq/pso-menu/session.json"
#define MENU_CONFIG  "/Customer/pso-menu/config.json"
#define MENU_ASSETS  "/home/chiq/lib/pso-menu/current"

static const char *const font_files[24] = {
    "DejaVuSans.ttf","DejaVuSans-Bold.ttf","DejaVuSerif.ttf","DejaVuSansMono.ttf",
    "LiberationSans-Regular.ttf","LiberationSerif-Regular.ttf","LiberationMono-Regular.ttf",
    "Hack-Regular.ttf","Lato-Regular.ttf","Quicksand-Regular.ttf",
    "FreeSans.ttf","FreeSerif.ttf","FreeMono.ttf",
    "NimbusSans-Regular.otf","NimbusRoman-Regular.otf","NimbusMonoPS-Regular.otf",
    "Cantarell-VF.otf","Amiga-Regular.ttf","3270-Regular.ttf","C-64-Regular.ttf",
    "Oxanium-Variable.ttf","Rajdhani-Regular.ttf","ShareTechMono-Regular.ttf",
    "Unifont-18.0.02.otf"
};
static const char *const theme_paths[] = {
    "themes/pso-cyan.theme", "themes/azure.theme", "themes/emerald.theme",
    "themes/amber.theme", "themes/violet.theme", "themes/monochrome.theme",
    "themes/silver.theme", "themes/gold.theme", "themes/crimson.theme",
    "themes/cobalt.theme", "themes/copper.theme", "themes/ice.theme",
    "themes/forest.theme", "themes/matrix.theme", "themes/mint.theme"
};

static volatile sig_atomic_t quit;
static void on_term(int sig) { quit = sig; }

typedef struct {
    int theme, rate, opacity, ratio, font_sel, display_path, height, scale;
    bool transparent;
    char assets[256];
} Session;

static Session session;
static PsoConfig preset;
static PsoTheme initial_theme, theme;
static char font_path[1024];
static PsoInput input;
static SDL_Renderer *renderer;
static Pso *ui;
static int fd = -1;
static bool ready;
static int color = -1;
static double selected_at;

static int jnum(json_t *o, const char *key, int fallback) {
    json_t *v = json_object_get(o, key);
    return json_is_integer(v) ? (int)json_integer_value(v) : fallback;
}

static void read_session(void) {
    session = (Session){ .theme = 0, .rate = 1, .opacity = 75, .ratio = 20,
        .font_sel = 0, .display_path = 0, .height = 1080, .scale = 100,
        .transparent = false, .assets = MENU_ASSETS };
    json_t *cfg = json_load_file(MENU_CONFIG, 0, NULL);
    if (cfg) {
        json_t *sup = json_object_get(cfg, "supervisor");
        const char *a = sup ? json_string_value(json_object_get(sup, "assets")) : NULL;
        if (a && *a) snprintf(session.assets, sizeof session.assets, "%s", a);
        json_decref(cfg);
    }
    json_t *st = json_load_file(MENU_SESSION, 0, NULL);
    if (!st) return;
    session.theme        = jnum(st, "theme", session.theme);
    session.rate         = jnum(st, "rate", session.rate);
    session.opacity      = jnum(st, "opacity", session.opacity);
    session.ratio        = jnum(st, "ratio", session.ratio);
    session.font_sel     = jnum(st, "font_sel", session.font_sel);
    session.display_path = jnum(st, "display_path", session.display_path);
    session.transparent  = jnum(st, "transparent", 1) != 0;
    json_decref(st);
    if (session.theme < 0 || session.theme > 14) session.theme = 0;
    if (session.rate < 0 || session.rate > 2) session.rate = 1;
    if (session.font_sel < 0 || session.font_sel > 23) session.font_sel = 0;
}

static bool load_preset(void) {
    char path[1024];
    snprintf(path, sizeof path, "%s/presets/sweetspot.conf", session.assets);
    if (!pso_config_load_path(path, &preset)) {
        fprintf(stderr, "hello: cannot load preset %s\n", path);
        return false;
    }
    snprintf(font_path, sizeof font_path, "%s/assets/fonts/%s",
             session.assets, font_files[session.font_sel]);
    return true;
}

/* Menu-exact init order (menu.c:346-395), minus cyber/icons/restore. */
static bool ui_start(int *w_out, int *h_out) {
    float rs = session.scale > 0 ? session.scale / 100.f : 1.f;
    if (rs < 0.25f || rs > 1.f || !isfinite(rs)) rs = 1.f;
    int h = (int)lroundf(session.height * rs);
    h &= ~1;
    if (h < 180) h = 180;
    int w = h * 16 / 9;
    w &= ~1;
    *w_out = w; *h_out = h;

    fprintf(stderr, "hello: ui_start entry assets='%s'\n", session.assets);
    if (!display_open(w, h, session.display_path ? 0 : 1)) {
        fprintf(stderr, "hello: display open failed\n");
        return false;
    }
    /* Identity FX: no scan/vig/curve/fringe/bloom. `lines` is the bake
       resolution the menu always passes (h/3) even with FX off. */
    fprintf(stderr, "hello: display opened %dx%d\n", w, h);
    display_effects(0.f, 0.f, (float)(h > 1 ? h / 3 : 1), 0.f, 0.f, 0.f);
    display_set_warp(preset.warp_x / 10000.f, preset.warp_y / 10000.f,
                     preset.corner / 10000.f);
    fprintf(stderr, "hello: effects+warp set\n");

#ifdef PSO_TV
    renderer = pso_gl_renderer_create(w, h);
    fprintf(stderr, "hello: gl renderer %p\n", (void *)renderer);
#else
    SDL_Window *win = SDL_CreateWindow("PSO hello", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_ALLOW_HIGHDPI);
    renderer = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
#endif
    if (!renderer || SDL_RenderSetLogicalSize(renderer, W, H)) {
        fprintf(stderr, "hello: renderer create failed\n");
        return false;
    }
    ui = pso_create(renderer, font_path, PSO_SS_FONT_SIZE);
    fprintf(stderr, "hello: pso_create %p assets='%s'\n", (void *)ui,
            session.assets);
    if (!ui) return false;

    pso_get_theme(ui, &initial_theme);
    fprintf(stderr, "hello: get_theme assets='%s'\n", session.assets);
    initial_theme.fill = (SDL_Color){ preset.red, preset.green,
                                      preset.blue, 255 };
    pso_panel_material(ui, (PsoPanelMaterial){ preset.thickness,
        preset.gap, preset.contrast, preset.gradient, preset.radius });
    fprintf(stderr, "hello: panel_material assets='%s'\n", session.assets);
    pso_frame_material(ui, (PsoFrameMaterial){ preset.frame_style,
        preset.frame_width, preset.frame_shadow_depth, preset.frame_shadow,
        preset.frame_highlight });
    fprintf(stderr, "hello: frame_material assets='%s'\n", session.assets);
    pso_crt(ui, (PsoCrt){0});
    pso_focus_set(ui, 5);
    color = -1;
    fprintf(stderr, "hello: ui_start done assets='%s'\n", session.assets);
    return true;
}

static bool draw_frame(double t, int w, int h) {
    if (color != session.theme) {
        color = session.theme;
        theme = initial_theme;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", session.assets,
                 theme_paths[color]);
        if (color && !pso_theme_load_file(path, &theme)) {
            fprintf(stderr, "hello: theme load failed %s (theme=%d)\n",
                    path, color);
            return false;
        }
    }
    pso_begin(ui, t);

    /* Menu order: raw theme first (menu.c:449), then the per-frame
       opacity wrap inside draw (launcher.inc:98). */
    pso_theme(ui, theme);
    {
        PsoTheme base;
        pso_get_theme(ui, &base);
        pso_theme(ui, pso_theme_opacity(base,
            pso_opacity_level(session.opacity, session.ratio, 0)));
    }

    /* Transparency test: alpha-0 clear leaves whatever is behind the
       layer visible; panels/text keep their own alpha. */
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, session.transparent ? 0 : 255);
    SDL_RenderClear(renderer);

    /* BISECT level 2: panels + text, no marquee/icons. */
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 140, W - 2 * PSO_SS_MARGIN,
                             820}, NULL);
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 48, W - 2 * PSO_SS_MARGIN,
                             PSO_SS_HEADER}, "PSO HELLO");
    pso_text(ui, 80, 72, "Hello - pso-style canvas test");
    pso_panel(ui, (SDL_Rect){300, 480, 220, 160}, "live");
    char line[64];
    snprintf(line, sizeof line, "t=%.1fs  %dx%d  theme %d",
             t, w, h, session.theme);
    pso_text(ui, 200, 700, line);
    pso_text_wrapped(ui, (SDL_Rect){200, 740, 900, 120},
        "display path test", 30, 6);
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 980, 902, PSO_SS_FOOTER}, NULL);
    pso_text(ui, 72, 996, "PSO hello - display path test");
    pso_panel(ui, (SDL_Rect){970, 980, 902, PSO_SS_FOOTER}, NULL);
    {
        PsoControlHint hints[8];
        int n = 0;
        hints[n++] = pso_control_action(NULL, &input.bindings, PSO_BACK,
                                        false, "Quit");
        pso_controls_marquee(ui, (SDL_Rect){994, 996, 854, 44}, hints, n,
                             t, PSO_SS_MARQUEE_SPEED);
    }
    pso_end(ui);
    SDL_RenderPresent(renderer);
#ifdef PSO_TV
    if (!display_frame_gl(pso_gl_canvas_texture(renderer), w, h))
        return false;
#endif
    return true;

    /* Full draw (unused during bisect). */
    if (0) {
    {
        PsoTheme base;
        pso_get_theme(ui, &base);
        pso_theme(ui, pso_theme_opacity(base,
            pso_opacity_level(session.opacity, session.ratio, 0)));
    }

    /* Transparency test: alpha-0 clear leaves whatever is behind the
       layer visible; panels/text keep their own alpha. */
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, session.transparent ? 0 : 255);
    SDL_RenderClear(renderer);

    /* Header band — same geometry as the menu grid page. */
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 140, W - 2 * PSO_SS_MARGIN,
                             820}, NULL);
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 48, W - 2 * PSO_SS_MARGIN,
                             PSO_SS_HEADER}, "PSO HELLO");
    pso_text(ui, 80, 72, "Hello — pso-style canvas test");
    if (t - selected_at > 0)
        pso_text_aligned(ui, (SDL_Rect){1240, 64, 620, 54},
                         "rendering", PSO_TEXT_RIGHT);

    /* Animated box: moves with t — proves frames are live, not frozen. */
    float px = 300 + 700 * (0.5f + 0.5f * sinf((float)t * 1.7f));
    SDL_Rect box = { (int)px, 480, 220, 160 };
    pso_panel(ui, box, "live");
    char line[64];
    snprintf(line, sizeof line, "t=%.1fs  %dx%d  theme %d",
             t, w, h, session.theme);
    pso_text(ui, 200, 700, line);
    pso_text_wrapped(ui, (SDL_Rect){200, 740, 900, 120},
        "This app is calqued on pso-menu: same display.c, same "
        "glrenderer, same 1080p canvas, same footer. No effects, "
        "optional transparency. OK/BACK/RED/GREEN exits to the menu.",
        30, 6);

    /* Footer — same two-panel layout as launcher.inc footer(). */
    {
        PsoControlHint hints[8];
        int n = 0;
        hints[n++] = pso_control_action(NULL, &input.bindings, PSO_BACK,
                                        false, "Quit");
        pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 980, 902, PSO_SS_FOOTER}, NULL);
        pso_text(ui, 72, 996, "PSO hello — display path test");
        pso_panel(ui, (SDL_Rect){970, 980, 902, PSO_SS_FOOTER}, NULL);
        pso_controls_marquee(ui, (SDL_Rect){994, 996, 854, 44}, hints, n,
                             t, PSO_SS_MARQUEE_SPEED);
    }
    pso_end(ui);

    SDL_RenderPresent(renderer);
#ifdef PSO_TV
    if (!display_frame_gl(pso_gl_canvas_texture(renderer), w, h)) {
        fprintf(stderr, "hello: display_frame_gl failed egl=0x%x gl=0x%x\n",
                eglGetError(), glGetError());
        return false;
    }
#endif
    return true;
    }
    return false;
}

int main(void) {
    setvbuf(stderr, NULL, _IONBF, 0);
    quit = 0;
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGPIPE, SIG_IGN);

    int result = 1;
    int w = W, h = H;

    fd = getenv("PSO_FD") ? atoi(getenv("PSO_FD")) : -1;
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    read_session();
    fprintf(stderr, "hello: session assets='%s' theme=%d font=%d\n",
            session.assets, session.theme, session.font_sel);
    if (!load_preset()) goto done;
    fprintf(stderr, "hello: preset loaded assets='%s'\n", session.assets);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)) goto done;
    pso_input_init(&input, NULL);
    fprintf(stderr, "hello: input init assets='%s'\n", session.assets);

    if (!ui_start(&w, &h)) goto done;

    /* The remote packet that launched us (e.g. OK) is still queued on
       PSO_FD and would read as an instant quit. Ignore input briefly. */
    Uint32 input_live = SDL_GetTicks() + 800;

    for (;;) {
        if (quit) break;
        Uint32 start = SDL_GetTicks();
        SDL_Event e;
        while (SDL_PollEvent(&e))
            if (e.type == SDL_QUIT) quit = 1;
        if (fd >= 0) {
            char buf[256];
            ssize_t n = recv(fd, buf, sizeof buf - 1, MSG_DONTWAIT);
            if (!n || (n < 0 && errno != EAGAIN && errno != EINTR)) break;
            if (n > 0 && SDL_GetTicks() >= input_live) {
                buf[n] = 0;
                char *cur = buf;
                int code, value, used;
                while (sscanf(cur, "%d %d%n", &code, &value, &used) == 2) {
                    cur += used;
                    while (*cur == ' ' || *cur == '\t') cur++;
                    if (*cur == '\n' || *cur == '\r') cur++;
                    if (!*cur) break;
                    /* value: 1=press 2=repeat 0=release; act on press only */
                    if (value == 1 && (code == 28 || code == 158 ||
                                       code == 398 || code == 399))
                        quit = 1;
                }
            }
        }
        if (quit) break;
        if (!draw_frame(SDL_GetTicks() / 1000.0, w, h)) {
            fprintf(stderr, "hello: draw_frame failed\n");
            break;
        }
        if (!ready) {
            if (fd < 0 || send(fd, "READY", 5, MSG_NOSIGNAL) != 5) break;
            ready = true;
        }
        static const int fps_values[] = { 15, 30, 60 };
        Uint32 frame_ms = 1000 / fps_values[session.rate];
        Uint32 elapsed = SDL_GetTicks() - start;
        if (elapsed < frame_ms) SDL_Delay(frame_ms - elapsed);
    }
    result = 0;

done:
    if (ui) pso_destroy(ui);
    pso_panel_cache_flush();
    if (renderer) {
#ifdef PSO_TV
        pso_gl_renderer_destroy(renderer);
#else
        SDL_DestroyRenderer(renderer);
#endif
    }
    display_close();
    SDL_Quit();
    return result;
}
