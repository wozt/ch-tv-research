/* mdmpplay - play media through playbin2/mdmp and set the mdmp display
 * rectangle once the media item exists (rect props fail with Item=null
 * if applied before CreateMediaItem).
 * Usage: mdmpplay "<uri>" [x y w h]
 * Built like gstprobe (soft-float, TV glibc 2.18, no gst headers). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int  gst_init(int *argc, char ***argv);
extern void *gst_parse_launch(const char *pipeline_description, void **error);
extern int  gst_element_set_state(void *element, int state);
extern void *gst_bin_iterate_recurse(void *bin);
extern int  gst_iterator_foreach(void *it, void *func, void *data);
extern char *gst_object_get_name(void *element);
extern int  g_object_set(void *object, const char *first_property_name, ...);
extern void *g_main_loop_new(void *context, int is_running);
extern void  g_main_loop_run(void *loop);
extern void  g_timeout_add(unsigned int interval, void *function, void *data);
extern int  g_main_context_iteration(void *context, int may_block);
extern int  usleep(unsigned int usec);

#define GST_STATE_PLAYING 4

static int g_x = 0, g_y = 0, g_w = 1920, g_h = 1080;
static int g_app_type = -1; /* -1 = don't touch */
static const char *g_app_str = NULL;
static void *g_mdmp;

/* called for every descendant element of playbin2 */
static void find_mdmp(void *elem, void *data)
{
    char *name;
    if (g_mdmp)
        return;
    name = gst_object_get_name(elem);
    fprintf(stderr, "[mdmpplay] elem '%s'\n", name ? name : "?");
    if (name && strncmp(name, "mdmp", 4) == 0) {
        g_mdmp = elem;
    }
}

static void apply_rect(void)
{
    if (!g_mdmp)
        return;
    g_object_set(g_mdmp,
                 "rect-x", g_x,
                 "rect-y", g_y,
                 "rect-width", g_w,
                 "rect-height", g_h,
                 "rect-video-mute", 0,
                 "rect-keep-ratio", 1,
                 "media-type-hint", 2,
                 NULL);
    if (g_app_type >= 0)
        g_object_set(g_mdmp, "app-type-hint", g_app_type, NULL);
    fprintf(stderr, "[mdmpplay] rect set %d,%d %dx%d\n", g_x, g_y, g_w, g_h);
    /* rect-set is likely an action flag: set it last */
    g_object_set(g_mdmp, "rect-set", 1, NULL);
    fprintf(stderr, "[mdmpplay] rect-set triggered\n");
}

int main(int argc, char **argv)
{
    const char *uri;
    void *err = NULL;
    void *elem, *loop;
    int tries;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    gst_init(&argc, &argv);

    uri = (argc > 1) ? argv[1] : getenv("MDMPPLAY_URI");
    if (!uri) {
        fprintf(stderr, "usage: mdmpplay <uri> [x y w h]\n");
        return 2;
    }
    if (argc > 5) {
        g_x = atoi(argv[2]); g_y = atoi(argv[3]);
        g_w = atoi(argv[4]); g_h = atoi(argv[5]);
    }
    if (argc > 6)
        g_app_type = atoi(argv[6]);
    if (argc > 7)
        g_app_str = argv[7];

    char pipe[1024];
    snprintf(pipe, sizeof(pipe), "playbin2 uri=%s", uri);
    fprintf(stderr, "[mdmpplay] pipeline: %s\n", pipe);

    elem = gst_parse_launch(pipe, &err);
    if (!elem) {
        fprintf(stderr, "[mdmpplay] parse failed\n");
        return 1;
    }
    /* PAUSED first: uridecodebin autoplugs mdmp0, then we set the media
     * hints BEFORE CreateMediaItem runs (they go into ST_MEDIA_INFO) */
    gst_element_set_state(elem, 3 /* GST_STATE_PAUSED */);
    for (tries = 0; tries < 100 && !g_mdmp; tries++) {
        void *it = gst_bin_iterate_recurse(elem);
        usleep(100000);
        if (it)
            gst_iterator_foreach(it, find_mdmp, NULL);
    }
    if (g_mdmp) {
        g_object_set(g_mdmp, "media-type-hint", 2, NULL);
        if (g_app_type >= 0)
            g_object_set(g_mdmp, "app-type-hint", g_app_type, NULL);
        if (g_app_str)
            g_object_set(g_mdmp, "apptype-hint-string", g_app_str, NULL);
        fprintf(stderr, "[mdmpplay] hints set (app-type=%d str=%s)\n",
                g_app_type, g_app_str ? g_app_str : "-");
    }
    gst_element_set_state(elem, GST_STATE_PLAYING);

    for (tries = 0; tries < 100 && !g_mdmp; tries++) {
        void *it = gst_bin_iterate_recurse(elem);
        usleep(100000);
        if (it)
            gst_iterator_foreach(it, find_mdmp, NULL);
    }
    if (!g_mdmp) {
        fprintf(stderr, "[mdmpplay] mdmp element not found\n");
    } else {
        /* bounded retries: enough for CreateMediaItem, no service hammering */
        int i;
        for (i = 0; i < 6; i++) {
            usleep(500000);
            apply_rect();
        }
    }

    loop = g_main_loop_new(NULL, 0);
    g_main_loop_run(loop);
    return 0;
}
