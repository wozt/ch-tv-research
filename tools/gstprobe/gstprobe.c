/* gstprobe.c - minimal GStreamer 0.10 runner for CHiQ TV.
 * Builds a pipeline with gst_parse_launch and runs it WITHOUT installing
 * gst-launch's SIGSEGV handler, so a crash produces a real core dump.
 * gst_main() is a macro over glib's main loop in gst 0.10, so we call
 * g_main_loop_run directly.
 * Usage: gstprobe "<pipeline string>"  (or GST_PROBE_PIPE env) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int  gst_init(int *argc, char ***argv);
extern void *gst_parse_launch(const char *pipeline_description, void **error);
extern int  gst_element_set_state(void *element, int state);

extern void *g_main_loop_new(void *context, int is_running);
extern void  g_main_loop_run(void *loop);
extern void  g_main_loop_unref(void *loop);

#define GST_STATE_PLAYING 4

int main(int argc, char **argv) {
    const char *pipe;
    void *err = NULL;
    void *elem, *loop;

    gst_init(&argc, &argv);

    pipe = (argc > 1) ? argv[1] : getenv("GST_PROBE_PIPE");
    if (!pipe) {
        fprintf(stderr, "usage: gstprobe \"<pipeline>\"\n");
        return 2;
    }
    fprintf(stderr, "[gstprobe] pipeline: %s\n", pipe);

    elem = gst_parse_launch(pipe, &err);
    if (!elem) {
        fprintf(stderr, "[gstprobe] parse_launch failed\n");
        return 1;
    }
    fprintf(stderr, "[gstprobe] pipeline parsed, setting PLAYING\n");
    gst_element_set_state(elem, GST_STATE_PLAYING);
    fprintf(stderr, "[gstprobe] entering main loop\n");
    loop = g_main_loop_new(NULL, 0);
    g_main_loop_run(loop);
    fprintf(stderr, "[gstprobe] main loop returned\n");
    return 0;
}
