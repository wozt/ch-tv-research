/* gstpads - list pad templates of a gst-0.10 element factory */
#include <gst/gst.h>

static void dump_pad(GstPad *pad, gboolean is_src, const char *label)
{
    GstPadTemplate *templ = gst_pad_get_pad_template(pad);
    GstCaps *caps = templ ? gst_pad_template_get_caps(templ) : NULL;
    gchar *cs = caps ? gst_caps_to_string(caps) : g_strdup("(no caps)");
    fprintf(stderr, "  %s pad %-12s caps: %.160s\n", is_src ? "SRC" : "SINK",
            gst_pad_get_name(pad), cs);
    g_free(cs);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "mdmp";
    gst_init(&argc, &argv);
    GstElementFactory *f = gst_element_factory_find(name);
    if (!f) { fprintf(stderr, "factory '%s' not found\n", name); return 1; }
    fprintf(stderr, "factory %s klass=%s rank=%d\n", name,
            gst_element_factory_get_klass(f),
            gst_element_factory_get_rank(f));
    GstElement *el = gst_element_factory_create(f, NULL);
    if (!el) { fprintf(stderr, "cannot instantiate\n"); return 1; }
    GList *pads = gst_element_class_list_pad_templates(GST_ELEMENT_GET_CLASS(el));
    for (GList *l = pads; l; l = l->next) {
        GstPadTemplate *t = l->data;
        GstCaps *caps = gst_pad_template_get_caps(t);
        gchar *cs = caps ? gst_caps_to_string(caps) : g_strdup("?");
        fprintf(stderr, "  %s template %-16s caps: %.200s\n",
                GST_PAD_TEMPLATE_DIRECTION(t) == GST_PAD_SRC ? "SRC " : "SINK",
                gst_pad_template_get_name(t), cs);
        g_free(cs);
    }
    GList *pl = gst_element_iterate_src_pads(el);
    for (GList *l = pl; l; l = l->next)
        dump_pad(l->data, TRUE, "");
    pl = gst_element_iterate_dest_pads(el);
    for (GList *l = pl; l; l = l->next)
        dump_pad(l->data, FALSE, "");
    return 0;
}
