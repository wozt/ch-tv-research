#define _DEFAULT_SOURCE
/* dfbplay - play media via playbin2/mdmp and render video into OUR OWN
 * DirectFB window surface by injecting it into the dfbvideosink "surface"
 * property BEFORE the pipeline leaves NULL state (the sink does its DF
 * setup at NULL->READY; a NULL surface makes it grab video layer 2 and
 * fail). The sink Locks the surface and memcpy's decoded frames into it,
 * so the surface pixel format must match the negotiated video caps.
 *
 * Usage: dfbplay <uri> [x y w h] [layer_id] [pixfmt]
 *   x y w h   window geometry (default 0 0 640 360)
 *   layer_id  DirectFB display layer id (default -1 = auto: 0,2,1,3..15)
 *   pixfmt    DF pixel format name (YV12 I420 NV12 NV21 NV16 YUY2 UYVY
 *             ARGB RGB32); default NV12 - rerun with the right one if
 *             the image is garbage (caps are logged at runtime)
 *
 * Soft-float armel build for CHiQ TV (glibc 2.18), like mdmpplay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <directfb.h>

/* ---- gstreamer/glib (no headers on build host) ---- */
extern int  gst_init(int *argc, char ***argv);
extern void *gst_element_factory_make(const char *factory_name, const char *name);
extern int  gst_element_set_state(void *element, int state);
extern void *gst_bin_iterate_recurse(void *bin);
extern int  gst_iterator_foreach(void *it, void *func, void *data);
extern char *gst_object_get_name(void *element);
extern int  g_object_set(void *object, const char *first_property_name, ...);
extern void *g_main_loop_new(void *context, int is_running);
extern void  g_main_loop_run(void *loop);
extern unsigned int g_timeout_add(unsigned int interval, void *function, void *data);
extern void *gst_element_get_bus(void *element);
extern void *gst_bus_timed_pop_filtered(void *bus, unsigned long long timeout, unsigned int types);
extern void *gst_message_get_structure(void *message);
extern const char *gst_structure_get_name(void *structure);
extern int   gst_message_parse_error(void *message, void **err, char **debug);
extern void  gst_mini_object_unref(void *message);
extern void  g_main_loop_quit(void *loop);
extern void *gst_element_get_static_pad(void *element, const char *padname);
extern void *gst_pad_get_caps(void *pad);
extern void *gst_caps_get_structure(void *caps, unsigned int index);
extern int  gst_structure_get_fourcc(void *structure, const char *name, unsigned int *value);
extern int  gst_structure_get_int(void *structure, const char *name, int *value);
extern void  gst_caps_unref(void *caps);
extern void *gst_query_new_position(int format);
extern void *gst_query_new_duration(int format);
extern int   gst_element_query(void *element, void *query);
extern int   gst_query_parse_position(void *query, int *format, long long *pos);
extern int   gst_query_parse_duration(void *query, int *format, long long *dur);

#define GST_STATE_NULL     1
#define GST_STATE_PAUSED  3
#define GST_STATE_PLAYING 4

static int g_x = 0, g_y = 0, g_w = 640, g_h = 360;
static int g_layer_arg = -1;
static DFBSurfacePixelFormat g_fmt = DSPF_NV12;
static void *g_mdmp, *g_sink, *g_bin, *g_bus, *g_loop;
static int g_done, g_argc;
static char **g_argv;
static int g_prev_src = -1;   /* input source to restore on exit */
static int g_no_switch;       /* NOSWITCH env: never touch input source */
static IDirectFB *g_dfb;
static IDirectFBDisplayLayer *g_layer;
static IDirectFBWindow *g_win;
static IDirectFBSurface *g_surf;

/* ---- input source switching via TvManager (static binder methods) ----
 * MM_CreateMediaItem is refused unless the system input source is
 * STORAGE (34); on exit we restore the previous source (usually HDMI3)
 * so the TV does not stay on a black storage screen. */
extern void *dlopen(const char *filename, int flags);
extern char *dlerror(void);
extern void *dlsym(void *handle, const char *symbol);
typedef int (*getsrc_t)(void);
typedef int (*setsrc4_t)(int, int, int, int);

static void *tvmanager_handle(void)
{
    static void *h;
    if (!h) {
        dlopen("libmdroid.so", 2 | 0x100);
        dlopen("libtvoscommon.so", 2 | 0x100);
        h = dlopen("libtvmanager.so", 2 | 0x100);
        fprintf(stderr, "[dfbplay] libtvmanager: %s\n",
                h ? "ok" : dlerror());
    }
    return h;
}

static int src_get(void)
{
    void *h = tvmanager_handle();
    getsrc_t f = h ? (getsrc_t)dlsym(h, "_ZN9TvManager21getCurrentInputSourceEv") : NULL;
    return f ? f() : -1;
}

static int src_set(int src)
{
    void *h = tvmanager_handle();
    setsrc4_t f = h ? (setsrc4_t)dlsym(h, "_ZN9TvManager14setInputSourceEibbb") : NULL;
    if (!f)
        return -1;
    int r = f(src, 1, 0, 0);
    fprintf(stderr, "[dfbplay] setInputSource(%d) -> %d\n", src, r);
    return r;
}

static void on_signal(int sig)
{
    fprintf(stderr, "[dfbplay] signal %d -> quitting\n", sig);
    g_done = 1;
    if (g_loop)
        g_main_loop_quit(g_loop);
}

static DFBResult dfberr(const char *what, DFBResult r)
{
    fprintf(stderr, "[dfbplay] %s: %s\n", what, DirectFBErrorString(r));
    return r;
}

static void find_elems(void *elem, void *data)
{
    char *name;
    if (g_mdmp)
        return;
    name = gst_object_get_name(elem);
    if (name && strncmp(name, "mdmp", 4) == 0 && !g_mdmp) {
        g_mdmp = elem;
        fprintf(stderr, "[dfbplay] found %s\n", name);
    }
}

static void scan_elems(void *bin)
{
    void *it = gst_bin_iterate_recurse(bin);
    if (it)
        gst_iterator_foreach(it, find_elems, NULL);
}

static DFBSurfacePixelFormat fmt_name_to_df(const char *s)
{
    if (!strcasecmp(s, "YV12"))  return DSPF_YV12;
    if (!strcasecmp(s, "I420"))  return DSPF_I420;
    if (!strcasecmp(s, "NV12"))  return DSPF_NV12;
    if (!strcasecmp(s, "NV21"))  return DSPF_NV21;
    if (!strcasecmp(s, "NV16"))  return DSPF_NV16;
    if (!strcasecmp(s, "YUY2") || !strcasecmp(s, "YUYV")) return DSPF_YUY2;
    if (!strcasecmp(s, "UYVY"))  return DSPF_UYVY;
    if (!strcasecmp(s, "ARGB"))  return DSPF_ARGB;
    if (!strcasecmp(s, "RGB32")) return DSPF_RGB32;
    return DSPF_UNKNOWN;
}

static const char *df_fmt_name(DFBSurfacePixelFormat f)
{
    switch (f) {
    case DSPF_YV12:  return "YV12";
    case DSPF_I420:  return "I420";
    case DSPF_NV12:  return "NV12";
    case DSPF_NV21:  return "NV21";
    case DSPF_NV16:  return "NV16";
    case DSPF_YUY2:  return "YUY2";
    case DSPF_UYVY:  return "UYVY";
    case DSPF_ARGB:  return "ARGB";
    case DSPF_RGB32: return "RGB32";
    default:         return "?";
    }
}

static int try_layer(DFBDisplayLayerID id, int w, int h, DFBSurfacePixelFormat fmt)
{
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBWindow *win = NULL;
    IDirectFBSurface *surf = NULL;
    DFBResult r;
    DFBWindowDescription d;

    r = g_dfb->GetDisplayLayer(g_dfb, id, &layer);
    if (r != DFB_OK || !layer) {
        fprintf(stderr, "[dfbplay] layer %u: GetDisplayLayer failed\n", id);
        return -1;
    }
    layer->SetCooperativeLevel(layer, DLSCL_SHARED);
    memset(&d, 0, sizeof(d));
    d.flags = DWDESC_CAPS | DWDESC_WIDTH | DWDESC_HEIGHT |
              DWDESC_PIXELFORMAT | DWDESC_POSX | DWDESC_POSY;
    d.caps = DWCAPS_NODECORATION | DWCAPS_NOFOCUS;
    d.width = w; d.height = h;
    d.pixelformat = fmt;
    d.posx = g_x; d.posy = g_y;
    r = layer->CreateWindow(layer, &d, &win);
    if (r != DFB_OK) {
        fprintf(stderr, "[dfbplay] layer %u: CreateWindow %s failed: %s\n",
                id, df_fmt_name(fmt), DirectFBErrorString(r));
        return -1;
    }
    win->SetOpacity(win, 255);
    win->GetSurface(win, &surf);
    g_layer = layer; g_win = win; g_surf = surf;
    fprintf(stderr, "[dfbplay] window on layer %u %dx%d %s at %d,%d\n",
            id, w, h, df_fmt_name(fmt), g_x, g_y);
    {
        /* IDirectFBSurface vtable: priv,magic then fn ptrs; GetPixelFormat
         * is IDATA slot 6 -> void** index 8. Print the format the layer
         * ACTUALLY gave us (CreateWindow may silently substitute). */
        typedef int (*gpf_t)(void *, int *);
        void **vt = (void **)surf;
        int actual = -1;
        gpf_t gpf = vt ? (gpf_t)vt[8] : NULL;
        if (gpf && gpf(surf, &actual) == 0)
            fprintf(stderr, "[dfbplay] surface actual pixfmt=%d (%s)\n",
                    actual, df_fmt_name((DFBSurfacePixelFormat)actual));
        else
            fprintf(stderr, "[dfbplay] GetPixelFormat failed\n");
    }
    return 0;
}

/* tvos RAM patch table: gate bypass + re-init assert bypass. Applied at
 * startup (STORAGE source gate would refuse MM_CreateMediaItem while the
 * real input stays HDMI3) and restored on exit so the service returns to
 * stock behavior. RAM-only: gone on reboot anyway. */
static const struct { unsigned long addr; unsigned char patch[4]; unsigned char orig[4]; } g_tvos_patches[] = {
    { 0x460ed084, {0x0b, 0x00, 0x00, 0xea}, {0x0b, 0x00, 0x00, 0x0a} },
    /* re-init assert bypass: DISABLED by default — forcing the re-init
     * path makes the service display path take over the main window
     * (fullscreen pink video). Only needed if a second media item hits
     * the assert; set TVOS_ASSERT_PATCH=1 to enable. */
};
static const struct { unsigned long addr; unsigned char patch[4]; unsigned char orig[4]; } g_tvos_patch_assert =
    { 0x4318375c, {0x58, 0xff, 0xff, 0xea}, {0x58, 0xff, 0xff, 0x0a} };

static int tvos_mem_write(const unsigned char *b, int restore)
{
    DIR *d = opendir("/proc");
    struct dirent *de;
    int n, i, f, m;
    char path[64], comm[32];
    if (!d)
        return -1;
    while ((de = readdir(d))) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9')
            continue;
        snprintf(path, sizeof path, "/proc/%s/comm", de->d_name);
        f = open(path, O_RDONLY);
        if (f < 0)
            continue;
        n = read(f, comm, sizeof comm - 1);
        close(f);
        if (n <= 0)
            continue;
        comm[n] = 0;
        if (strncmp(comm, "tvos", 4))
            continue;
        snprintf(path, sizeof path, "/proc/%s/mem", de->d_name);
        m = open(path, O_RDWR);
        if (m < 0)
            break;
        int cnt = (int)(sizeof g_tvos_patches / sizeof g_tvos_patches[0]);
        int i;
        /* restore always covers the assert patch too (writing orig bytes
         * is a no-op if it was never applied) */
        for (i = 0; i < cnt + ((restore || getenv("TVOS_ASSERT_PATCH")) ? 1 : 0); i++) {
            const unsigned char *w;
            unsigned long addr;
            if (i == cnt) {
                addr = g_tvos_patch_assert.addr;
                w = restore ? g_tvos_patch_assert.orig : g_tvos_patch_assert.patch;
            } else {
                addr = g_tvos_patches[i].addr;
                w = restore ? g_tvos_patches[i].orig : g_tvos_patches[i].patch;
            }
            if (pwrite(m, w, 4, (off_t)addr) != 4) {
                fprintf(stderr, "[dfbplay] tvos patch write failed @%lx\n", addr);
                break;
            }
        }
        close(m);
        closedir(d);
        return 0;
    }
    closedir(d);
    return -1;
}

static void tvos_apply_patches(void)
{
    if (!getenv("NOPATCH") && tvos_mem_write(NULL, 0) == 0)
        fprintf(stderr, "[dfbplay] tvos RAM patches applied\n");
    else if (!getenv("NOPATCH"))
        fprintf(stderr, "[dfbplay] WARNING: tvos not found, no patches\n");
}

/* restore stock bytes inside tvos RAM: undo the runtime patches applied
 * for the STORAGE-gate bypass so the service is back to unmodified
 * behavior before we exit (clean teardown, safe source switches) */
static void tvos_restore_patches(void)
{
    if (tvos_mem_write(NULL, 1) == 0)
        fprintf(stderr, "[dfbplay] tvos RAM patches restored\n");
}

/* glib timeout: bus watch (EOS/ERROR -> quit) + report sink caps once */
static int tick(void *data)
{
    static int caps_logged;

    if (g_done)
        return 0;

    {
        /* pop ALL bus messages: mdmp may signal end-of-stream with a
         * message other than EOS (custom/eos on a pad). Log each type
         * once so we can see what actually arrives. */
        void *msg = gst_bus_timed_pop_filtered(g_bus, 0, 0xffffffffu);
        static char seen[64][32];
        static int nseen;
        if (msg) {
            void *mstruct = gst_message_get_structure(msg);
            const char *mname = mstruct ? gst_structure_get_name(mstruct) : "?";
            int known = 0, k;
            for (k = 0; k < nseen; k++)
                if (!strcmp(seen[k], mname ? mname : "?")) { known = 1; break; }
            if (!known && nseen < 64) {
                strncpy(seen[nseen++], mname ? mname : "?", 31);
                fprintf(stderr, "[dfbplay] bus message '%s'\n",
                        mname ? mname : "?");
            }
            if (mname && (strstr(mname, "EOS") || strstr(mname, "Error"))) {
                fprintf(stderr, "[dfbplay] bus message '%s' -> quitting\n",
                        mname);
                if (strstr(mname, "Error")) {
                    void *gerr = NULL; char *dbg = NULL;
                    if (gst_message_parse_error(msg, &gerr, &dbg)) {
                        char *emsg = gerr ? *(char **)((char *)gerr + 8) : NULL;
                        fprintf(stderr, "[dfbplay] ERROR: %s\n",
                                emsg ? emsg : "(no message)");
                        if (dbg)
                            fprintf(stderr, "[dfbplay] debug: %s\n", dbg);
                    }
                }
                gst_mini_object_unref(msg);
                g_done = 1;
                if (g_loop)
                    g_main_loop_quit(g_loop);
                return 0;
            }
            gst_mini_object_unref(msg);
        }
    }

    scan_elems(g_bin);

    /* push the display rect to mdmp for the first ~2s: the service-side
     * video plane is positioned by MM_SetDisplayRectangle, independent of
     * the gst sinks */
    static int rect_ticks;
    if (g_mdmp && rect_ticks < 40) {
        g_object_set(g_mdmp,
                "rect_x", g_x, "rect_y", g_y,
                "rect_width", g_w, "rect_height", g_h,
                "rect_set", 1, "rect_video_mute", 0, NULL);
        rect_ticks++;
    }

    /* EOS fallback: mdmp renders through the service so its src pads may
     * never propagate a bus EOS to fakesink. Poll position vs duration
     * (GST_FORMAT_TIME = 2) and quit when playback reaches the end. */
    static int eos_ticks;
    if (g_bin && ++eos_ticks % 10 == 0) {   /* every ~500 ms */
        void *qp = gst_query_new_position(2);
        void *qd = gst_query_new_duration(2);
        int fp = 0, fd = 0;
        long long pos = -1, dur = -1;
        if (qp && gst_element_query(g_bin, qp) &&
            gst_query_parse_position(qp, &fp, &pos)) {
            if (qd && gst_element_query(g_bin, qd) &&
                gst_query_parse_duration(qd, &fd, &dur) &&
                dur > 0 && pos >= dur - 400000000LL) {
                fprintf(stderr, "[dfbplay] position %lld/%lld -> EOS\n",
                        pos, dur);
                g_done = 1;
                if (g_loop)
                    g_main_loop_quit(g_loop);
            }
        }
        if (qp) gst_mini_object_unref(qp);
        if (qd) gst_mini_object_unref(qd);
    }

    /* present our window surface: the sink memcpy's frames into it but
     * may never Flip - do it ourselves (~20fps at 50ms tick) */
    if (g_surf)
        g_surf->Flip(g_surf, NULL, DSFLIP_ONCE);

    /* once the sink exists and caps are negotiated (w/h nonzero), log
     * them so we can check the surface format matches */
    if (!caps_logged && g_sink) {
        void *pad = gst_element_get_static_pad(g_sink, "sink");
        void *caps = pad ? gst_pad_get_caps(pad) : NULL;
        if (caps) {
            void *st = gst_caps_get_structure(caps, 0);
            int w = 0, h = 0; unsigned fcc = 0;
            if (st) {
                gst_structure_get_int(st, "width", &w);
                gst_structure_get_int(st, "height", &h);
                gst_structure_get_fourcc(st, "format", &fcc);
            }
            if (w > 0 && h > 0) {
                fprintf(stderr, "[dfbplay] sink caps: %dx%d fcc=%08x "
                        "(surface fmt=%s %dx%d)\n",
                        w, h, fcc, df_fmt_name(g_fmt), g_w, g_h);
                gst_caps_unref(caps);
                caps_logged = 1;
            }
        }
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *uri;
    void *elem, *loop, *vsink, *asink;
    int tries, i;
    int service_display;
    DFBResult ret;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    g_argc = argc; g_argv = argv;
    gst_init(&argc, &argv);

    uri = (argc > 1) ? argv[1] : getenv("DFBPLAY_URI");
    if (!uri) {
        fprintf(stderr, "usage: dfbplay <uri> [x y w h] [layer] [pixfmt]\n");
        return 2;
    }
    if (argc > 5) { g_x = atoi(argv[2]); g_y = atoi(argv[3]);
                    g_w = atoi(argv[4]); g_h = atoi(argv[5]); }
    if (argc > 6) g_layer_arg = atoi(argv[6]);
    if (argc > 7) {
        g_fmt = fmt_name_to_df(argv[7]);
        if (g_fmt == DSPF_UNKNOWN) {
            fprintf(stderr, "[dfbplay] bad pixfmt '%s'\n", argv[7]);
            return 2;
        }
    }

    service_display = getenv("DFBVID") && !strcmp(getenv("DFBVID"), "fakesink");

    /* remember the input source now; the switch to STORAGE happens only
     * once our DF window exists, so early DF failures change nothing */
    g_no_switch = getenv("NOSWITCH") != NULL;
    g_prev_src = src_get();
    fprintf(stderr, "[dfbplay] input source was %d noswitch=%d\n",
            g_prev_src, g_no_switch);

    /* patch tvos RAM: bypass the STORAGE source gate so media items are
     * accepted while the real input stays on HDMI3 (restored on exit) */
    tvos_apply_patches();

    /* DirectFB is only needed for the dfbvideosink surface-injection path.
     * In service-display mode the video plane is owned by MMPlayerService and
     * an unused DF window would only show an uninitialized coloured frame. */
    if (!service_display) {
        ret = DirectFBInit(&g_argc, &g_argv);
        if (ret) { dfberr("DirectFBInit", ret); return 1; }
        ret = DirectFBCreate(&g_dfb);
        if (ret) { dfberr("DirectFBCreate", ret); return 1; }

        if (g_layer_arg >= 0) {
            if (try_layer((DFBDisplayLayerID)g_layer_arg, g_w, g_h, g_fmt) != 0) {
                fprintf(stderr, "[dfbplay] requested layer %d failed\n", g_layer_arg);
                return 1;
            }
        } else {
            /* auto: primary first (proven visible), then the video layers */
            static const int order[] = { 0, 2, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
            for (i = 0; i < (int)(sizeof(order)/sizeof(order[0])); i++) {
                if (try_layer((DFBDisplayLayerID)order[i], g_w, g_h, g_fmt) == 0)
                    break;
            }
            if (!g_win) {
                fprintf(stderr, "[dfbplay] no layer accepted the window\n");
                return 1;
            }
        }
    }

    /* media items are refused unless the input source is STORAGE (34):
     * switch now that our window exists, restore on exit */
    if (!g_no_switch && g_prev_src >= 0 && g_prev_src != 34)
        src_set(34);

    /* build playbin2 with real sinks and inject our surface immediately */
    elem = gst_element_factory_make("playbin2", NULL);
    if (!elem) {
        fprintf(stderr, "[dfbplay] playbin2 factory failed\n");
        if (g_prev_src >= 0 && g_prev_src != 34) src_set(g_prev_src);
        return 1;
    }
    /* DFBVID=fakesink: discard decoded frames in gst and let the mmplayer
     * SERVICE display path show the video at the mdmp rect instead */
    if (service_display) {
        vsink = gst_element_factory_make("fakesink", NULL);
        g_object_set(vsink, "sync", 0, NULL);
        g_object_set(elem, "video-sink", vsink, NULL);
        asink = gst_element_factory_make("fakesink", NULL);
        g_object_set(asink, "sync", 0, NULL);
        g_object_set(elem, "audio-sink", asink, NULL);
        fprintf(stderr, "[dfbplay] video-sink=fakesink (service display)\n");
    } else {
        vsink = gst_element_factory_make("dfbvideosink", NULL);
        /* audio: alsasink chokes on mdmp's raw format and kills the
         * pipeline; use fakesink unless DFBAUDIO env asks for alsa */
        asink = gst_element_factory_make(
            getenv("DFBAUDIO") ? "alsasink" : "fakesink", NULL);
        fprintf(stderr, "[dfbplay] sinks: video=%p audio=%p surface=%p\n",
                vsink, asink, (void *)g_surf);
        if (vsink) {
            g_object_set(elem, "video-sink", vsink, NULL);
            g_object_set(vsink, "surface", (void *)g_surf, NULL);
            g_sink = vsink;
        }
        if (asink)
            g_object_set(elem, "audio-sink", asink, NULL);
    }
    g_object_set(elem, "uri", uri, NULL);

    gst_element_set_state(elem, GST_STATE_PAUSED);

    /* wait for mdmp to appear (autoplug during PAUSED) */
    for (tries = 0; tries < 80 && !g_mdmp; tries++) {
        scan_elems(elem);
        usleep(100000);
    }
    if (g_mdmp) {
        g_object_set(g_mdmp, "media-type-hint", 2, NULL);
        fprintf(stderr, "[dfbplay] mdmp hints set\n");
    } else {
        fprintf(stderr, "[dfbplay] WARNING: mdmp element not found\n");
    }

    gst_element_set_state(elem, GST_STATE_PLAYING);
    fprintf(stderr, "[dfbplay] playing\n");

    g_bin = elem;
    g_bus = gst_element_get_bus(elem);
    g_timeout_add(50, tick, NULL);

    loop = g_main_loop_new(NULL, 0);
    g_loop = loop;
    g_main_loop_run(loop);

    /* clean teardown: NULL state lets mdmp release the media item on the
     * service instead of leaking a slot until the zombie timeout */
    gst_element_set_state(elem, GST_STATE_NULL);
    usleep(300000);

    /* restore the input source (HDMI3 etc.) so the TV is not left on the
     * black storage screen */
    if (!g_no_switch && g_prev_src >= 0 && g_prev_src != 34)
        src_set(g_prev_src);

    /* undo our tvos RAM patches last: the service goes back to stock
     * behavior so nothing is left in a patched/broken state */
    tvos_restore_patches();

    return 0;
}
