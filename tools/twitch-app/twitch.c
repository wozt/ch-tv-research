/* twitch-app — Twitch viewer PSOAPP for CHiQ U43H7L.
 *
 * Lite mode: no retro FX, no overclock, no curve, no CRT — plain
 * canvas at 1080p. The UI layer follows the pso-menu standard exactly
 * (same init order, same frame body, same footer, same session.json
 * snapshot) so the app is indistinguishable from a native PSO surface.
 *
 * Display ownership — the handoff that must stay clean:
 *   MODE_UI     the app owns DirectFB layer 1 and flips GL frames
 *               (login / browse / chat screens).
 *   MODE_VIDEO  the app has released the layer (display_release) so
 *               omx-fhd owns it exclusively through the GE path. No GL
 *               work happens in this mode; input stays live and
 *               player_poll() drives the transition back. Two flippers
 *               on one DirectFB surface is what produced garbage
 *               frames, so the handoff is explicit: ui_stop() BEFORE
 *               player_start(), ui_start() AFTER player_stop() reports
 *               the layer free.
 *
 * Remote map (PSO_FD "code value" packets, same codes as pso-menu):
 *   103/108/105/106  arrows           -> pso_action
 *   28 (value 1)     OK/SELECT         -> pso_action PSO_OK
 *   158 (value 1)    BACK             -> screen pop / stop video / quit
 *   398 RED          chat fullscreen / back to video
 *   399 GREEN        fullscreen <-> 720p windowed video
 *   400 YELLOW       cycle quality 360p30 -> 360p60 -> source
 *   401 BLUE         next stream (video) / refresh catalog (browse)
 *
 * TODO (skeleton): real Twitch OAuth device flow + GQL/usher resolve
 * in api.c; HLS fetch path in player.c (pip ffmpeg has no TLS/http);
 * chat content (IRC/EventSub) in SCR_CHAT.
 */
#define _GNU_SOURCE
#include <SDL.h>
#include <jansson.h>
#include <psomenu.h>
#include <pso_theme_file.h>
#include <pso_config.h>
#include <pso_control_icons.h>
#include <pso_input.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "presets/sweetspot_ui.h"

#include "display.h"
#include "api.h"
#include "player.h"

void pso_panel_cache_flush(void);
void pso_desc_reset(void);
void pso_desc_add(SDL_Rect r, const char *d);
const char *pso_desc_lookup(Pso *p);
/* Exported by upstream core.c / render_fast.c — used by menu.c the same
   way (local extern there too). Needed for the custom footer below. */
int pso_ui_font_height(const Pso *p);
void pso_ui_text_size(const Pso *p, const char *text, int *w, int *h);
void pso_fill(Pso *p, SDL_Rect r, SDL_Color c);

#define W 1920
#define H 1080

#define MENU_SESSION "/home/chiq/pso-menu/session.json"
#define MENU_CONFIG  "/Customer/pso-menu/config.json"
#define MENU_ASSETS  "/home/chiq/lib/pso-menu/current"
#define TOKEN_PATH   TWITCH_TOKEN_PATH

/* Same table as pso-menu (menu.c:16): session.json "font_sel" picks
   the file under assets/fonts/. */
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

static const char *const quality_names[] = { "360p30", "360p60", "source" };
static const int fps_values[] = { 15, 30, 60 };

enum { SCR_LOGIN, SCR_BROWSE, SCR_CHAT };
enum { MODE_UI, MODE_VIDEO };

static volatile sig_atomic_t quit;
static void on_term(int sig) { quit = sig; }

/* Session snapshot — the same knobs pso-menu persists in session.json,
   so the app matches whatever look the menu had when it handed over. */
typedef struct {
    int theme, rate, opacity, ratio, cyber_alpha, font_sel;
    int display_path, height, scale;
    bool cyber_on, glyphs_on, transparent;
    char assets[256];
} Session;

static Session session;
static PsoConfig preset;
static PsoTheme initial_theme, theme;
static char font_path[1024];
static PsoInput input;
static PsoControlIcons *prompts;      /* NULL: text hints, like the menu */
static SDL_Renderer *renderer;
static Pso *ui;
static int fd = -1;
static bool ready;

/* App state */
static int screen = SCR_LOGIN, mode = MODE_UI;
static int selected, count, quality;
static bool chat_on = true, fullscreen = true, player_failed, pending_play;
static bool have_token;
static char token[256], url[512], channel[64], status[160];
static TwitchStream list[TWITCH_MAX_CHANNELS];
/* pso_desc_add() stores the pointer, not a copy (render_fast.c:245) —
   descriptions must outlive the frame, so row descs use a static pool
   like the menu's literals, never a stack buffer. */
static char desc_pool[TWITCH_MAX_CHANNELS][320];
static PsoScrollView scroll;
static bool scroll_ready;
static int color = -1;
static double selected_at, prompt_at;
static int prompt_page = -1, prompt_popup = -1;
static bool prompt_controller;

/* Remote key repeat — same semantics as pso-menu key(): one action per
   frame, press then gated repeats. */
static int held;
static Uint32 next_repeat;
#define REPEAT_DELAY 400
#define REPEAT_MS    120

static void set_status(const char *msg) {
    snprintf(status, sizeof status, "%s", msg);
    selected_at = SDL_GetTicks() / 1000.0;
}

/* ---------------- session / preset ---------------- */

static int jnum(json_t *o, const char *key, int fallback) {
    json_t *v = json_object_get(o, key);
    return json_is_integer(v) ? (int)json_integer_value(v) : fallback;
}

static void read_session(void) {
    session = (Session){ .theme = 0, .rate = 1, .opacity = 75, .ratio = 20,
        .cyber_alpha = 25, .font_sel = 0, .display_path = 0,
        .height = 1080, .scale = 100,
        .cyber_on = true, .glyphs_on = true, .transparent = false,
        .assets = MENU_ASSETS };
    /* config.json carries assets/remote policy; session.json carries the
       live look. Both are read-only for the app. */
    json_t *cfg = json_load_file(MENU_CONFIG, 0, NULL);
    if (cfg) {
        json_t *sup = json_object_get(cfg, "supervisor");
        const char *a = sup ? json_string_value(json_object_get(sup, "assets")) : NULL;
        if (a && *a) snprintf(session.assets, sizeof session.assets, "%s", a);
        /* "transparent" is a display flag in config.json (config.c:92),
           not a session.json key — same source the menu uses. */
        json_t *d = json_object_get(cfg, "display");
        json_t *tr = d ? json_object_get(d, "transparent") : NULL;
        if (json_is_boolean(tr)) session.transparent = json_is_true(tr);
        json_decref(cfg);
    }
    json_t *st = json_load_file(MENU_SESSION, 0, NULL);
    if (!st) return;
    session.theme        = jnum(st, "theme", session.theme);
    session.rate         = jnum(st, "rate", session.rate);
    session.opacity      = jnum(st, "opacity", session.opacity);
    session.ratio        = jnum(st, "ratio", session.ratio);
    session.cyber_alpha  = jnum(st, "alpha", session.cyber_alpha);
    session.font_sel     = jnum(st, "font_sel", session.font_sel);
    session.display_path = jnum(st, "display_path", session.display_path);
    session.cyber_on     = jnum(st, "cyber", 1) != 0;
    session.glyphs_on    = jnum(st, "glyphs", 1) != 0;
    /* NOTE: no "transparent" here — it comes from config.json display.* */
    if (session.theme < 0 || session.theme > 14) session.theme = 0;
    if (session.rate < 0 || session.rate > 2) session.rate = 1;
    if (session.font_sel < 0 || session.font_sel > 23) session.font_sel = 0;
    json_decref(st);
}

static bool load_preset(void) {
    char path[1024];
    snprintf(path, sizeof path, "%s/presets/sweetspot.conf", session.assets);
    if (!pso_config_load_path(path, &preset)) {
        fprintf(stderr, "twitch: cannot load preset %s\n", path);
        return false;
    }
    snprintf(font_path, sizeof font_path, "%s/assets/fonts/%s",
             session.assets, font_files[session.font_sel]);
    return true;
}

/* ---------------- UI stack (MODE_UI only) ---------------- */

/* Mirror of the menu init order (menu.c:346-395): display -> effects ->
   warp -> renderer -> pso -> theme/materials. No gamma/fast/scan/bloom
   setters here — lite mode keeps them at identity and the frame loop
   applies the session values exactly like the menu does. */
static bool ui_start(void) {
    fprintf(stderr, "twitch: ui_start entry assets=%p '%s'\n",
            (void *)session.assets, session.assets);
    int w = W, h = H;
    float rs = session.scale > 0 ? session.scale / 100.f : 1.f;
    if (rs < 0.25f || rs > 1.f || !isfinite(rs)) rs = 1.f;
    h = (int)lroundf(session.height * rs);
    h &= ~1;
    if (h < 180) h = 180;
    w = h * 16 / 9;
    w &= ~1;

    if (!display_open(w, h, session.display_path ? 0 : 1)) {
        fprintf(stderr, "twitch: display open failed\n");
        return false;
    }
    /* Lite: identity FX map. `lines` is the bake resolution, not an
       effect — the menu always passes h/3 even with everything off. */
    display_effects(0.f, 0.f, (float)(h > 1 ? h / 3 : 1), 0.f, 0.f, 0.f);
    display_set_warp(preset.warp_x / 10000.f, preset.warp_y / 10000.f,
                     preset.corner / 10000.f);

#ifdef PSO_TV
    renderer = pso_gl_renderer_create(w, h);
#else
    SDL_Window *win = SDL_CreateWindow("Twitch", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, w, h, 0);
    renderer = win ? SDL_CreateRenderer(win, -1,
        SDL_RENDERER_SOFTWARE) : NULL;
#endif
    fprintf(stderr, "twitch: gl renderer %p\n", (void *)renderer);
    if (!renderer || SDL_RenderSetLogicalSize(renderer, W, H)) {
        fprintf(stderr, "twitch: renderer create failed\n");
        return false;
    }
    ui = pso_create(renderer, font_path, PSO_SS_FONT_SIZE);
    fprintf(stderr, "twitch: pso_create %p assets=%p '%s'\n", (void *)ui,
            (void *)session.assets, session.assets);
    if (!ui) return false;

    pso_get_theme(ui, &initial_theme);
    fprintf(stderr, "twitch: get_theme assets=%p\n", (void *)session.assets);
    initial_theme.fill = (SDL_Color){ preset.red, preset.green,
                                      preset.blue, 255 };
    pso_panel_material(ui, (PsoPanelMaterial){ preset.thickness,
        preset.gap, preset.contrast, preset.gradient, preset.radius });
    pso_frame_material(ui, (PsoFrameMaterial){ preset.frame_style,
        preset.frame_width, preset.frame_shadow_depth, preset.frame_shadow,
        preset.frame_highlight });
    fprintf(stderr, "twitch: materials assets=%p\n", (void *)session.assets);
    pso_crt(ui, (PsoCrt){0});
    pso_focus_set(ui, 5);
    color = -1;
    fprintf(stderr, "twitch: ui_start done assets=%p '%s'\n",
            (void *)session.assets, session.assets);
    return true;
}

static void ui_stop(void) {
    if (ui) { pso_destroy(ui); ui = NULL; }
    pso_panel_cache_flush();
    if (renderer) { SDL_DestroyRenderer(renderer); renderer = NULL; }
    /* Release, not close: the DirectFB client stays connected so
       display_open() re-acquires the layer when video hands it back.
       display_close() runs once at process exit. */
    display_release();
}

/* ---------------- screens ---------------- */

static void draw_header(const char *title, int *next) {
    (void)next;
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 48, W - 2 * PSO_SS_MARGIN,
                             PSO_SS_HEADER}, NULL);
    pso_text(ui, 80, 72, title);
    if (status[0])
        pso_text(ui, 1240, 72, status);
}

/* Footer — custom scrolling footer. Clipping goes through
   pso_scroll_view_begin/end, the same code path browse already uses on
   TV — raw SDL_RenderSetClipRect produced screen-wide "infinity"
   artifacts in this app. Visuals: scrolling description left, framed
   scrolling key chips right. */
static PsoScrollView foot_desc_view, foot_keys_view;
static bool foot_views_init;

static void draw_footer(double t) {
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 980, 902, PSO_SS_FOOTER}, NULL);
    pso_panel(ui, (SDL_Rect){970, 980, 902, PSO_SS_FOOTER}, NULL);
    PsoTheme th;
    pso_get_theme(ui, &th);
    if (!foot_views_init) {
        pso_scroll_view_init(&foot_desc_view);
        pso_scroll_view_init(&foot_keys_view);
        foot_views_init = true;
    }
    SDL_Rect content;

    /* --- left: scrolling description --- */
    static const char *last_desc;
    static double desc_at;
    const char *desc = status[0] ? status :
        screen == SCR_LOGIN  ? "Sign in or continue as guest" :
        screen == SCR_BROWSE ? "Pick a channel and press OK" :
                              "Live chat (skeleton)";
    if (!last_desc || strcmp(last_desc, desc)) { last_desc = desc; desc_at = t; }
    SDL_Rect area = {72, 996, 854, 44};
    int tw = 0, thh = 0;
    pso_ui_text_size(ui, desc, &tw, &thh);
    int dy = area.y + (area.h - thh) / 2;
    if (pso_scroll_view_begin(ui, &foot_desc_view, area, area.h, &content)) {
        if (tw <= area.w) {
            pso_text(ui, area.x, dy, desc);
        } else {
            int gap = area.w / 5; if (gap < 24) gap = 24;
            double period = tw + gap, speed = 75.0;
            int off = (int)fmod(fmod(t - desc_at, period / speed) * speed, period);
            pso_text(ui, area.x - off, dy, desc);
            pso_text(ui, area.x - off + tw + gap, dy, desc);
        }
        foot_desc_view.bar = (SDL_Rect){-64, -64, 8, 8};  /* offscreen */
        pso_scroll_view_end(ui, &foot_desc_view);
    }

    /* --- right: framed key hints, scrolling like the menu --- */
    bool pad = false;
    if (prompt_page != screen || prompt_popup != 0 ||
        prompt_controller != pad) {
        prompt_page = screen; prompt_popup = 0;
        prompt_controller = pad; prompt_at = t;
    }
    PsoControlHint h[16];
    int n = 0;
    h[n++] = pso_control_action(prompts, &input.bindings, PSO_UP, pad, "Up");
    h[n++] = pso_control_action(prompts, &input.bindings, PSO_DOWN, pad, "Down");
    h[n++] = pso_control_action(prompts, &input.bindings, PSO_LEFT, pad, "Left");
    h[n++] = pso_control_action(prompts, &input.bindings, PSO_RIGHT, pad, "Right");
    h[n++] = pso_control_action(prompts, &input.bindings,
        mode == MODE_VIDEO ? PSO_BACK : PSO_OK, pad,
        mode == MODE_VIDEO ? "Stop" :
        screen == SCR_CHAT ? "Resume" : "Select");
    if (screen != SCR_LOGIN || mode == MODE_VIDEO) {
        h[n++] = pso_control_named(prompts, "red", "RED", "Chat");
        h[n++] = pso_control_named(prompts, "green", "GREEN", "Fullscreen");
        h[n++] = pso_control_named(prompts, "yellow", "YELLOW", "Quality");
        h[n++] = pso_control_named(prompts, "blue", "BLUE",
                                   screen == SCR_BROWSE ? "Refresh" : "Next");
    }
    if (mode == MODE_UI && screen != SCR_LOGIN)
        h[n++] = pso_control_named(prompts, "exit", "EXIT", "Quit");

    SDL_Rect rarea = {994, 996, 854, 44};
    int fh = pso_ui_font_height(ui);
    int kh = fh + 8; if (kh > rarea.h - 4) kh = rarea.h - 4;
    int kw[16], dw[16], total = 0;
    for (int i = 0; i < n; i++) {
        pso_ui_text_size(ui, h[i].key ? h[i].key : "", &kw[i], NULL);
        pso_ui_text_size(ui, h[i].description ? h[i].description : "", &dw[i], NULL);
        kw[i] += 20;
        total += kw[i] + 12 + dw[i] + 32;
    }
    int period = total + 32, off = 0;
    bool scroll = total > rarea.w;
    if (scroll) {
        double speed = PSO_SS_MARQUEE_SPEED;
        off = (int)fmod(fmod(t - prompt_at, period / speed) * speed, period);
    }
    if (pso_scroll_view_begin(ui, &foot_keys_view, rarea, rarea.h, &content)) {
        for (int pass = 0; pass < (scroll ? 2 : 1); pass++) {
            int x = rarea.x - off + pass * period;
            for (int i = 0; i < n; i++) {
                SDL_Rect key = {x, rarea.y + (rarea.h - kh) / 2, kw[i], kh};
                pso_fill(ui, key, th.track);
                pso_fill(ui, (SDL_Rect){key.x, key.y, key.w, 1}, th.edge);
                pso_fill(ui, (SDL_Rect){key.x, key.y + key.h - 1, key.w, 1}, th.edge);
                pso_fill(ui, (SDL_Rect){key.x, key.y, 1, key.h}, th.edge);
                pso_fill(ui, (SDL_Rect){key.x + key.w - 1, key.y, 1, key.h}, th.edge);
                int kwid = 0, thh2 = 0;
                pso_ui_text_size(ui, h[i].key ? h[i].key : "", &kwid, &thh2);
                pso_text(ui, key.x + (key.w - kwid) / 2,
                         key.y + (key.h - thh2) / 2, h[i].key ? h[i].key : "");
                if (h[i].description)
                    pso_text(ui, x + kw[i] + 12,
                             rarea.y + (rarea.h - fh) / 2, h[i].description);
                x += kw[i] + 12 + dw[i] + 32;
            }
        }
        foot_keys_view.bar = (SDL_Rect){-64, -64, 8, 8};
        pso_scroll_view_end(ui, &foot_keys_view);
    }
}

static void draw_login(double t) {
    SDL_Rect body = {PSO_SS_MARGIN + PSO_SS_GRID_INSET, PSO_SS_GRID_TOP,
                     W - 2 * (PSO_SS_MARGIN + PSO_SS_GRID_INSET), 560};
    pso_panel(ui, body, "Twitch — sign in");
    pso_text(ui, body.x + 24, body.y + 60,
             "No Twitch account linked.");
    pso_text_wrapped(ui,
        (SDL_Rect){body.x + 24, body.y + 120, body.w - 48, 260},
        "Skeleton: drop an OAuth token into " TOKEN_PATH
        " (one line, chmod 600) and restart the app.\n\n"
        "TODO: device-code flow (twitch.tv/activate) + token refresh "
        "via Helix, implemented in api.c.",
        34, 8);
    pso_text(ui, body.x + 24, body.y + body.h - 70,
             have_token ? "Token file found." : "Token file missing.");
    SDL_Rect b = {body.x + 24, body.y + body.h - 60, 480, 56};
    pso_desc_add(b, "Browse channels without signing in.");
    if (pso_button(ui, b, "Continue as guest")) {
        screen = SCR_BROWSE;
        count = twitch_catalog(list, TWITCH_MAX_CHANNELS);
        set_status("Guest mode — directory is placeholder data");
    }
}

static void draw_browse(double t) {
    (void)t;
    SDL_Rect area = {100, 190, 1720, 740};
    if (!scroll_ready) {
        pso_scroll_view_init(&scroll);
        scroll.follow_focus = 1;
        scroll_ready = true;
    }
    SDL_Rect content;
    if (!pso_scroll_view_begin(ui, &scroll, area, 64 + count * 74 + 40,
                               &content))
        return;
    int cy = content.y, cx = content.x;
    if (count <= 0) {
        pso_panel(ui, (SDL_Rect){cx, cy, 1720, 200},
                  "Twitch — live channels");
        pso_text(ui, cx + 24, cy + 70,
                 "No channels. Press BLUE to refresh.");
        cy += 240;
    }
    for (int i = 0; i < count; i++) {
        TwitchStream *s = &list[i];
        char label[256];
        if (s->viewers >= 0)
            snprintf(label, sizeof label, "%s  —  %s  (%d viewers)",
                     s->channel, s->title, s->viewers);
        else
            snprintf(label, sizeof label, "%s  —  %s",
                     s->channel, s->title);
        SDL_Rect row = {cx, cy, 1720, 64};
        snprintf(desc_pool[i], sizeof desc_pool[i],
                 "Play %s on Twitch.", s->channel);
        pso_desc_add(row, desc_pool[i]);
        if (pso_button(ui, row, label)) {
            selected = i;
            set_status("Starting playback…");
            pending_play = true;   /* UI teardown deferred past this frame */
        }
        cy += 74;
    }
    pso_scroll_view_end(ui, &scroll);
}

static void draw_chat(double t) {
    (void)t;
    SDL_Rect body = {PSO_SS_MARGIN + PSO_SS_GRID_INSET, PSO_SS_GRID_TOP,
                     W - 2 * (PSO_SS_MARGIN + PSO_SS_GRID_INSET),
                     PSO_SS_GRID_HEIGHT - 120};
    pso_panel(ui, body, "Chat — skeleton");
    pso_text_wrapped(ui,
        (SDL_Rect){body.x + 24, body.y + 60, body.w - 48, body.h - 140},
        "Twitch chat is not wired yet.\n\n"
        "Planned: IRC (irc.chat.twitch.tv) for live messages, "
        "EventSub/WebSocket as a fallback.\n\n"
        "OK, RED or BACK resumes the stream.",
        36, 10);
    char line[256];
    snprintf(line, sizeof line, "Now: %s [%s]",
             channel[0] ? channel : "-",
             quality_names[quality < 0 || quality > 2 ? 0 : quality]);
    SDL_Rect r = {body.x + 24, body.y + body.h - 70, body.w - 48, 50};
    pso_desc_add(r, "Return to the stream.");
    pso_text(ui, r.x, r.y + 8, line);
}

/* One UI frame — same body order as the menu loop: theme, cyber (or
   clear), widgets, footer, present, display_frame_gl. Only called in
   MODE_UI. */
static bool draw_frame(double t, int w, int h) {
    /* Same as launcher.inc:96 — reset the desc registry every frame,
       before any widget registers its description. */
    pso_desc_reset();
    pso_begin(ui, t);

    /* Theme: reload file when the index changes, then the menu's
       per-frame opacity wrap (depth 0 = top level). */
    if (color != session.theme) {
        color = session.theme;
        theme = initial_theme;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", session.assets,
                 theme_paths[color]);
        if (color && !pso_theme_load_file(path, &theme)) {
            fprintf(stderr, "twitch: theme load failed %s\n", path);
            return false;
        }
    }
    pso_theme(ui, theme);
    {
        PsoTheme base;
        pso_get_theme(ui, &base);
        pso_theme(ui, pso_theme_opacity(base,
            pso_opacity_level(session.opacity, session.ratio, 0)));
    }

    /* Lite mode: no cyber background — plain clear, same as pso-hello. */
    SDL_SetRenderDrawColor(renderer, 0, 0, 0,
                           session.transparent ? 0 : 255);
    SDL_RenderClear(renderer);

    /* Same panel body as the menu grid page: header band, big framed
       content panel, footer. */
    pso_panel(ui, (SDL_Rect){PSO_SS_MARGIN, 140, W - 2 * PSO_SS_MARGIN,
                             820}, NULL);
    switch (screen) {
    case SCR_LOGIN:  draw_header("TWITCH", NULL); draw_login(t); break;
    case SCR_BROWSE: draw_header("TWITCH — LIVE", NULL); draw_browse(t); break;
    case SCR_CHAT:   draw_header("TWITCH — CHAT", NULL); draw_chat(t); break;
    }
    draw_footer(t);   /* TEMP: enabled to capture artifacts via tvsnap */
    pso_theme(ui, theme);
    pso_end(ui);

    SDL_RenderPresent(renderer);
#ifdef PSO_TV
    if (!display_frame_gl(pso_gl_canvas_texture(renderer), w, h)) {
        fprintf(stderr, "twitch: display_frame_gl failed\n");
        return false;
    }
#endif
    return true;
}

/* ---------------- playback / mode transitions ---------------- */

static void geometry_for(int *x, int *y, int *w, int *h) {
    if (fullscreen) {
        *x = 0; *y = 0; *w = 1920; *h = 1080;
    } else {
        *w = 1280; *h = 720;
        *x = (1920 - *w) / 2; *y = (1080 - *h) / 2;
    }
}

static bool resolve_and_start(const char *chan, int qual) {
    char u[512];
    if (!twitch_resolve(chan, qual, u, sizeof u)) return false;
    int x, y, w, h;
    geometry_for(&x, &y, &w, &h);
    snprintf(url, sizeof url, "%s", u);
    snprintf(channel, sizeof channel, "%s", chan);
    return player_start(u, x, y, w, h, 255);
}

/* Release the layer, then hand it to the video pipeline. On failure
   the UI comes straight back so the app never sits on black. */
static void start_playback(void) {
    TwitchStream *s = &list[selected];
    ui_stop();
    if (!resolve_and_start(s->channel, quality)) {
        player_failed = true;
        set_status(player_last_error()[0] ? player_last_error()
                                          : "Cannot resolve stream");
        ui_start();
        return;
    }
    player_failed = false;
    mode = MODE_VIDEO;
    set_status("Playing");
}

/* Stop the pipeline, wait for the layer to be free, bring the UI back. */
static void stop_playback(void) {
    player_stop();
    mode = MODE_UI;
    player_failed = false;
    if (!ui_start()) {
        fprintf(stderr, "twitch: ui restart failed\n");
        quit = 1;
    }
}

/* ---------------- input ---------------- */

static void app_action(int code, int value) {
    /* value: 1=press, 2=repeat, 0=release (same protocol as pso-menu). */
    if (!value) { if (held == code) held = 0; return; }

    if (code == 158 && value == 1) {           /* BACK */
        if (mode == MODE_VIDEO) {
            stop_playback();
            screen = SCR_BROWSE;
        } else if (screen == SCR_CHAT) {
            start_playback();
        } else if (screen == SCR_BROWSE) {
            quit = 1;
        } else {
            screen = SCR_BROWSE;
        }
        return;
    }

    if (mode == MODE_VIDEO) {
        /* No widget tree while the layer belongs to the decoder — the
           colour buttons still work so the experience stays reactive. */
        if (value != 1) return;
        switch (code) {
        case 398: /* RED: chat fullscreen — stop video, show chat UI. */
            chat_on = true;
            stop_playback();
            screen = SCR_CHAT;
            set_status("Chat — OK/BACK resumes the stream");
            break;
        case 399: /* GREEN: fullscreen <-> windowed, restart with new box. */
            fullscreen = !fullscreen;
            player_stop();
            if (resolve_and_start(channel, quality))
                set_status(fullscreen ? "Fullscreen" : "Windowed");
            else
                set_status(player_last_error());
            break;
        case 400: /* YELLOW: quality cycle, applies on restart. */
            quality = (quality + 1) % 3;
            set_status("Quality applies on next play");
            break;
        case 401: /* BLUE: next stream. */
            if (count > 0) {
                selected = (selected + 1) % count;
                player_stop();
                if (resolve_and_start(list[selected].channel, quality)) {
                    set_status("Next channel");
                } else {
                    set_status(player_last_error());
                    mode = MODE_UI;
                    ui_start();
                    screen = SCR_BROWSE;
                }
            }
            break;
        }
        return;
    }

    /* Chat screen has no widgets: OK or RED resumes playback. */
    if (screen == SCR_CHAT) {
        if (value != 1) return;
        if (code == 28 || code == 398) {
            if (code == 398) chat_on = false;
            start_playback();
        }
        return;
    }

    /* MODE_UI: same dispatch as pso-menu key() — arrows always act,
       the rest only on press (value==1). */
    Uint32 now = SDL_GetTicks();
    if (value == 2) {
        if (held != code || (Sint32)(now - next_repeat) < 0) return;
        next_repeat = now + REPEAT_MS;
    } else {
        held = code;
        next_repeat = now + REPEAT_DELAY;
    }
    switch (code) {
    case 103: pso_action(ui, PSO_UP);    return;
    case 108: pso_action(ui, PSO_DOWN);  return;
    case 105: pso_action(ui, PSO_LEFT);  return;
    case 106: pso_action(ui, PSO_RIGHT); return;
    }
    if (value != 1) return;
    if (code == 28) {
        pso_action(ui, PSO_OK);
    } else if (code == 401 && screen == SCR_BROWSE) {
        count = twitch_catalog(list, TWITCH_MAX_CHANNELS);
        set_status("Catalog refreshed");
    }
}

/* ---------------- main ---------------- */

int main(void) {
    setvbuf(stderr, NULL, _IONBF, 0);
    quit = 0;
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGPIPE, SIG_IGN);

    int result = 1;
    int w = W, h = H;

    /* Same as menu.c:328 / hello.c:335 — binds footer hint glyphs. */
    pso_input_init(&input, NULL);

    fd = getenv("PSO_FD") ? atoi(getenv("PSO_FD")) : -1;
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    /* Same as pso-menu: kill stale instances of ourselves so repeated
       launches never stack up holding the DFB layer. */
    {
        pid_t self = getpid();
        for (int round = 0; round < 50; round++) {
            bool alive = false;
            DIR *dir = opendir("/proc");
            if (!dir) break;
            struct dirent *de;
            while ((de = readdir(dir))) {
                if (de->d_name[0] < '1' || de->d_name[0] > '9') continue;
                pid_t pid = (pid_t)atoi(de->d_name);
                if (pid == self) continue;
                char p[64], comm[32] = {0};
                snprintf(p, sizeof p, "/proc/%d/comm", pid);
                FILE *f = fopen(p, "r");
                if (!f) continue;
                bool match = fgets(comm, sizeof comm, f) &&
                             !strncmp(comm, "pso-app-twit", 12);
                fclose(f);
                if (match) {
                    alive = true;
                    if (round == 0) kill(pid, SIGTERM);
                }
            }
            closedir(dir);
            if (!alive) break;
            usleep(50000);
        }
    }

    read_session();
    if (!load_preset()) goto done;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)) goto done;

    /* NOTE: no lhide at startup — it flips a raw frame into the layer-1
       surface, which can leave garbage in the EGL triple-buffer rotation
       (pso-hello proves the UI path is clean without it). lhide stays
       in player_stop() where it belongs: after omx-fhd releases. */

    if (!ui_start()) goto done;
    fprintf(stderr, "twitch: pre-loop assets=%p '%s'\n",
            (void *)session.assets, session.assets);
    have_token = twitch_token_load(token, sizeof token);
    if (have_token) {
        screen = SCR_BROWSE;
        count = twitch_catalog(list, TWITCH_MAX_CHANNELS);
        set_status("Signed in (token loaded)");
    }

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
            if (n > 0) {
                buf[n] = 0;
                /* Several "code value" lines can arrive in one recv. */
                char *cur = buf;
                int code, value, used;
                while (sscanf(cur, "%d %d%n", &code, &value, &used) == 2) {
                    app_action(code, value);
                    cur += used;
                    while (*cur == ' ' || *cur == '\t') cur++;
                    if (*cur == '\n' || *cur == '\r') cur++;
                    if (!*cur) break;
                }
            }
        }
        if (quit) break;

        if (mode == MODE_UI) {
            /* Recompute render size like ui_start did. */
            float rs = session.scale > 0 ? session.scale / 100.f : 1.f;
            if (rs < 0.25f || rs > 1.f || !isfinite(rs)) rs = 1.f;
            h = (int)lroundf(session.height * rs); h &= ~1;
            if (h < 180) h = 180;
            w = h * 16 / 9; w &= ~1;
            if (!draw_frame(SDL_GetTicks() / 1000.0, w, h)) {
                fprintf(stderr, "twitch: draw_frame failed\n");
                break;
            }
            /* READY goes out only after the first real frame — same
               handshake timing as the menu (menu.c:601). */
            if (!ready) {
                if (fd < 0 || send(fd, "READY", 5, MSG_NOSIGNAL) != 5)
                    break;
                ready = true;
            }
            if (pending_play) {
                pending_play = false;
                start_playback();
            }
        } else {
            PlayerState ps = player_poll();
            if (ps == PLAYER_ENDED || ps == PLAYER_FAILED) {
                set_status(ps == PLAYER_ENDED ? "Stream ended"
                                              : player_last_error());
                stop_playback();
                if (quit) break;
                screen = SCR_BROWSE;
            }
        }

        /* FPS cap: session rate like the menu (15/30/60). Video mode
           polls faster so BACK and the colour buttons stay snappy. */
        int fps = mode == MODE_VIDEO ? 60 : fps_values[session.rate];
        Uint32 frame_ms = 1000 / fps;
        Uint32 elapsed = SDL_GetTicks() - start;
        if (elapsed < frame_ms) SDL_Delay(frame_ms - elapsed);
    }
    result = 0;

done:
    player_stop();
    if (ui) { pso_destroy(ui); ui = NULL; }
    pso_panel_cache_flush();
    if (renderer) { SDL_DestroyRenderer(renderer); renderer = NULL; }
    display_close();
    SDL_Quit();
    return result;
}
