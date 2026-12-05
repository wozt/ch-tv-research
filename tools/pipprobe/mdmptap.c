#define _DEFAULT_SOURCE
/* mdmptap - play media via playbin2/mdmp with an appsink video sink and
 * DUMP every decoded buffer's metadata: caps, size, timestamp, and the
 * raw GstBuffer header words so we can locate data/size/pts offsets.
 * Audio goes to fakesink. The input source is switched to STORAGE (34)
 * for playback and restored on exit, same as dfbplay.
 *
 * Usage: mdmptap <uri> [max_buffers]
 *
 * Soft-float armel build for CHiQ TV (glibc 2.18), like dfbplay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>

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
extern void *gst_buffer_get_caps(void *buffer);
extern void *gst_app_sink_pull_buffer(void *appsink);
extern void *gst_app_sink_get_type(void);

#define GST_STATE_NULL     1
#define GST_STATE_PAUSED  3
#define GST_STATE_PLAYING 4

static void *g_mdmp, *g_sink, *g_bin, *g_bus, *g_loop;
static int g_done, g_maxbuf = 60, g_nbuf;
static int g_prev_src = -1;
static int g_no_switch;
static int g_is_appsink;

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
        fprintf(stderr, "[mdmptap] libtvmanager: %s\n",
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
    fprintf(stderr, "[mdmptap] setInputSource(%d) -> %d\n", src, r);
    return r;
}

static void on_signal(int sig)
{
    fprintf(stderr, "[mdmptap] signal %d -> quitting\n", sig);
    g_done = 1;
    if (g_loop)
        g_main_loop_quit(g_loop);
}

static void find_elems(void *elem, void *data)
{
    char *name;
    if (g_mdmp)
        return;
    name = gst_object_get_name(elem);
    if (name && strncmp(name, "mdmp", 4) == 0 && !g_mdmp) {
        g_mdmp = elem;
        fprintf(stderr, "[mdmptap] found %s\n", name);
    }
}

static void scan_elems(void *bin)
{
    void *it = gst_bin_iterate_recurse(bin);
    if (it)
        gst_iterator_foreach(it, find_elems, NULL);
}

static void dump_caps(void *caps, const char *tag)
{
    void *st = gst_caps_get_structure(caps, 0);
    int w = 0, h = 0, fps_n = 0, fps_d = 0; unsigned fcc = 0;
    if (st) {
        gst_structure_get_int(st, "width", &w);
        gst_structure_get_int(st, "height", &h);
        gst_structure_get_fourcc(st, "format", &fcc);
        /* framerate is a fraction; try int fields */
        gst_structure_get_int(st, "framerate", &fps_n);
    }
    fprintf(stderr, "[mdmptap] %s caps: %dx%d fcc=%08x fps=%d\n",
            tag, w, h, fcc, fps_n);
}

/* dump raw u32 words of GstBuffer header (offsets 0..96) once */
static void dump_buffer_words(void *buf)
{
    unsigned int *w = (unsigned int *)buf;
    int i;
    fprintf(stderr, "[mdmptap] GstBuffer words:");
    for (i = 4; i < 48; i++)
        fprintf(stderr, " [%d]=%08x", i * 4, w[i]);
    fprintf(stderr, "\n");
}

/* GstBuffer (gst 0.10): after GstMiniObject (~36B) come
 * guint8 *data; guint size; GstClockTime timestamp; ...
 * We probe offsets: word index for data/size/ts candidates. */
static int g_restore_after = -1;   /* MIDRESTORE: restore src after N bufs */
static int g_restored;

/* Scan the buffer header for (ptr,size) candidates and print head bytes
 * so one run reveals the real GstBuffer layout of this custom build. */
static void report_buffer(void *buf, int idx)
{
    void *caps = gst_buffer_get_caps(buf);
    unsigned int *w = (unsigned int *)buf;
    static int caps_done;
    int i;

    if (!caps_done && caps) {
        dump_caps(caps, "buffer");
        gst_caps_unref(caps);
        caps_done = 1;
    }
    if (idx == 0)
        dump_buffer_words(buf);

    for (i = 8; i < 44; i++) {
        unsigned int p = w[i];
        unsigned int sz;
        unsigned char *d;
        if (p < 0x10000 || p >= 0xC0000000u)
            continue;
        sz = w[i + 1];
        if (sz == 0 || sz > 0x8000000u)
            continue;
        d = (unsigned char *)p;
        fprintf(stderr, "[mdmptap] buf %d cand @%d: ptr=%08x sz=%u "
                "head=%02x%02x%02x%02x %02x%02x%02x%02x\n",
                idx, i * 4, p, sz,
                d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        if (i > 16)
            break;
    }

    if (idx < 3 || idx % 30 == 0)
        fprintf(stderr, "[mdmptap] buf %d done\n", idx);

    /* MID-PLAYBACK SOURCE RESTORE TEST */
    if (g_restore_after >= 0 && !g_restored && idx >= g_restore_after) {
        g_restored = 1;
        fprintf(stderr, "[mdmptap] *** restoring input source %d mid-play ***\n",
                g_prev_src);
        if (!g_no_switch && g_prev_src >= 0)
            src_set(g_prev_src);
    }
}

static int tick(void *data)
{
    void *msg;

    if (g_done)
        return 0;

    /* drain bus messages (log types once, quit on EOS/Error) */
    while ((msg = gst_bus_timed_pop_filtered(g_bus, 0, 0xffffffffu))) {
        void *mstruct = gst_message_get_structure(msg);
        const char *mname = mstruct ? gst_structure_get_name(mstruct) : "?";
        static char seen[64][32];
        static int nseen;
        int known = 0, k;
        for (k = 0; k < nseen; k++)
            if (!strcmp(seen[k], mname ? mname : "?")) { known = 1; break; }
        if (!known && nseen < 64) {
            strncpy(seen[nseen++], mname ? mname : "?", 31);
            fprintf(stderr, "[mdmptap] bus message '%s'\n", mname ? mname : "?");
        }
        if (mname && (strstr(mname, "EOS") || strstr(mname, "Error"))) {
            fprintf(stderr, "[mdmptap] bus '%s' -> quitting\n", mname);
            gst_mini_object_unref(msg);
            g_done = 1;
            if (g_loop) g_main_loop_quit(g_loop);
            return 0;
        }
        gst_mini_object_unref(msg);
    }

    scan_elems(g_bin);

    /* EOS fallback via position/duration (appsink may never see EOS) */
    static int eos_ticks;
    if (g_bin && ++eos_ticks % 25 == 0) {
        void *qp = gst_query_new_position(2);
        void *qd = gst_query_new_duration(2);
        int fp = 0, fd = 0;
        long long pos = -1, dur = -1;
        if (qp && gst_element_query(g_bin, qp) &&
            gst_query_parse_position(qp, &fp, &pos)) {
            if (qd && gst_element_query(g_bin, qd) &&
                gst_query_parse_duration(qd, &fd, &dur) &&
                dur > 0 && pos >= dur - 400000000LL) {
                fprintf(stderr, "[mdmptap] position %lld/%lld -> EOS\n",
                        pos, dur);
                g_done = 1;
                if (g_loop) g_main_loop_quit(g_loop);
            }
        }
        if (qp) gst_mini_object_unref(qp);
        if (qd) gst_mini_object_unref(qd);
    }

    return 1;
}

/* dedicated pull thread: gst_app_sink_pull_buffer blocks, so it must
 * NOT run on the glib main loop (bus watch, EOS queries, src restore) */
extern int pthread_create(void *thread, const void *attr,
                          void *(*start_routine)(void *), void *arg);
extern int pthread_detach(void *thread);

static void *tap_thread(void *arg)
{
    while (!g_done && g_sink && g_nbuf < g_maxbuf) {
        void *buf = gst_app_sink_pull_buffer(g_sink);
        if (!buf) {
            fprintf(stderr, "[mdmptap] appsink EOS after %d buffers\n",
                    g_nbuf);
            break;
        }
        report_buffer(buf, g_nbuf);
        gst_mini_object_unref(buf);
        g_nbuf++;
    }
    if (g_nbuf >= g_maxbuf)
        fprintf(stderr, "[mdmptap] reached %d buffers\n", g_maxbuf);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *uri;
    void *elem, *loop, *vsink, *asink;
    int tries;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    gst_init(&argc, &argv);

    uri = (argc > 1) ? argv[1] : getenv("MDMPTAP_URI");
    if (!uri) {
        fprintf(stderr, "usage: mdmptap <uri> [max_buffers]\n");
        return 2;
    }
    if (argc > 2)
        g_maxbuf = atoi(argv[2]);
    {
        const char *mr = getenv("MIDRESTORE");
        if (mr)
            g_restore_after = atoi(mr);
    }
    g_no_switch = getenv("NOSWITCH") != NULL;

    g_prev_src = src_get();
    fprintf(stderr, "[mdmptap] input source was %d noswitch=%d\n",
            g_prev_src, g_no_switch);

    if (!g_no_switch && g_prev_src >= 0 && g_prev_src != 34)
        src_set(34);

    elem = gst_element_factory_make("playbin2", NULL);
    if (!elem) {
        fprintf(stderr, "[mdmptap] playbin2 factory failed\n");
        if (g_prev_src >= 0 && g_prev_src != 34) src_set(g_prev_src);
        return 1;
    }

    {
        const char *fds = getenv("FDSINK");
        if (fds) {
            /* fdsink writes every buffer's raw data to a file: verifies
             * whether mdmp pushes ALL decoded frames and in which layout */
            int fd = open(fds, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                vsink = gst_element_factory_make("fdsink", NULL);
                if (vsink) {
                    g_object_set(vsink, "sync", 0, "fd", fd, NULL);
                    g_object_set(elem, "video-sink", vsink, NULL);
                    g_sink = vsink;
                    fprintf(stderr, "[mdmptap] video-sink=fdsink fd=%d %s\n",
                            fd, fds);
                } else {
                    fprintf(stderr, "[mdmptap] no fdsink factory\n");
                    close(fd);
                }
            } else {
                perror("open fdsink path");
            }
        }
    }
    if (!g_sink && getenv("FSDUMP")) {        /* fakesink with dump=1 writes every received buffer to disk:
         * tells us if mdmp pushes ALL decoded frames or just preroll */
        vsink = gst_element_factory_make("fakesink", NULL);
        if (vsink) {
            g_object_set(vsink, "sync", 0, "dump", 1,
                         "dump-location", "/tmp/fdump", NULL);
            g_object_set(elem, "video-sink", vsink, NULL);
            g_sink = vsink;
            fprintf(stderr, "[mdmptap] video-sink=fakesink(dump)\n");
        }
    } else if (!g_sink) {
        vsink = gst_element_factory_make("appsink", NULL);
        if (!vsink)
            vsink = gst_element_factory_make("app", NULL);
        if (vsink) {
            /* no max-buffers/sync overrides: let appsink defaults rule,
             * they may gate how many frames mdmp pushes downstream */
            g_object_set(elem, "video-sink", vsink, NULL);
            g_sink = vsink;
            g_is_appsink = 1;
            fprintf(stderr, "[mdmptap] video-sink=%s\n",
                    gst_object_get_name(vsink));
        } else {
            fprintf(stderr, "[mdmptap] WARNING: no appsink, using fakesink\n");
            vsink = gst_element_factory_make("fakesink", NULL);
            if (vsink) {
                g_object_set(vsink, "sync", 0, NULL);
                g_object_set(elem, "video-sink", vsink, NULL);
                g_sink = vsink;
            }
        }
    }
    asink = gst_element_factory_make("fakesink", NULL);
    if (asink) {
        g_object_set(asink, "sync", 0, NULL);
        g_object_set(elem, "audio-sink", asink, NULL);
    }
    g_object_set(elem, "uri", uri, NULL);

    gst_element_set_state(elem, GST_STATE_PAUSED);

    for (tries = 0; tries < 80 && !g_mdmp; tries++) {
        scan_elems(elem);
        usleep(100000);
    }
    if (g_mdmp) {
        g_object_set(g_mdmp, "media-type-hint", 2, NULL);
        fprintf(stderr, "[mdmptap] mdmp hints set\n");
    } else {
        fprintf(stderr, "[mdmptap] WARNING: mdmp element not found\n");
    }

    gst_element_set_state(elem, GST_STATE_PLAYING);
    fprintf(stderr, "[mdmptap] playing\n");

    g_bin = elem;
    g_bus = gst_element_get_bus(elem);
    g_timeout_add(20, tick, NULL);

    if (g_is_appsink) {
        void *th;
        if (pthread_create(&th, NULL, tap_thread, NULL) == 0)
            pthread_detach(th);
        else
            fprintf(stderr, "[mdmptap] pthread_create failed\n");
    }

    loop = g_main_loop_new(NULL, 0);
    g_loop = loop;
    g_main_loop_run(loop);

    gst_element_set_state(elem, GST_STATE_NULL);
    usleep(300000);
    if (!g_no_switch && g_prev_src >= 0 && g_prev_src != 34)
        src_set(g_prev_src);
    return 0;
}
