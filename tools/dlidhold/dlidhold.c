/* dlidhold - DLID1 broker: reserve the 60 Hz hardware overlay plane.

 * Chicken/sraf_browser grabs DLID1's mode lock shortly after boot
 * ("Resource is locked" for any later SetConfiguration), which silently
 * killed the PIP's resize to 1080p. This daemon connects early via
 * FastLogo.sh, takes DLSCL_ADMINISTRATIVE, forces 1920x1080 + triple
 * buffering, then brokers the layer for every role:
 *
 *   role: holder (default)   - we keep admin + 1080p60; clients that only
 *                              need the current mode (omx-fhd PIP,
 *                              dfb2i tests) work as plain SHARED clients.
 *   role: lease              - any process holding an flock on a file in
 *                              /home/chiq/dlid1.d/ asks for exclusive use;
 *                              we release our layer handle entirely.
 *   role: pso session        - pso-supervisor flocks
 *                              /home/chiq/pso-menu/.lock for its whole
 *                              session; probed directly for compatibility.
 *   role: regions            - any client with an active region on the
 *                              layer (stock OSD, sraf_browser, ...) makes
 *                              us yield so it can configure freely.
 *
 * Yield = full layer Release (coops and config are per-handle). Re-lock
 * is automatic ~100 ms after the last lease/region disappears; chicken
 * re-grabbing admin meanwhile is retried by acquire().
 *
 * Lease protocol for new apps:  int fd=open("/home/chiq/dlid1.d/<role>",
 *   O_CREAT|O_RDWR,0600); flock(fd,LOCK_EX); ...use layer...; exit (the
 *   kernel drops the flock). A stale file without a holder is NOT a
 *   lease — crash-safe by construction.
 *
 * Runtime disable: killall dlidhold (restores 1280x720 on the way out). */
#include <dirent.h>
#include <directfb.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>

static volatile sig_atomic_t stop;
static void on_term(int s) { (void)s; stop = 1; }

static void logline(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", buf);
    fflush(stderr);
}

static IDirectFB *dfb;
static IDirectFBDisplayLayer *layer;

static int acquire(void)
{
    if (dfb->GetDisplayLayer(dfb, 1, &layer) != DFB_OK)
        return -1;
    /* Retry the coop request: chicken may hold admin transiently. */
    for (int i = 0; i < 40 && !stop; i++) {
        if (layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE) == DFB_OK)
            return 0;
        usleep(25000);
    }
    layer->Release(layer);
    layer = NULL;
    return -1;
}

static void assert_mode(void)
{
    DFBDisplayLayerConfig lc;
    if (layer->GetConfiguration(layer, &lc) != DFB_OK)
        return;
    int changed = 0;
    if (lc.width != 1920 || lc.height != 1080) {
        lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
        lc.width = 1920;
        lc.height = 1080;
        changed = 1;
    }
    if (lc.buffermode != DLBM_TRIPLE) {
        lc.flags |= DLCONF_BUFFERMODE;
        lc.buffermode = DLBM_TRIPLE;
        changed = 1;
    }
    if (!changed)
        return;
    DFBDisplayLayerConfigFlags failed = 0;
    if (layer->TestConfiguration(layer, &lc, &failed) == DFB_OK &&
        layer->SetConfiguration(layer, &lc) == DFB_OK)
        logline("dlidhold: reasserted %dx%d buf=%d", lc.width, lc.height,
                lc.buffermode);
}

/* pso-supervisor holds an flock on this file for the whole menu
   session (the file itself persists, so existence proves nothing —
   only a failed LOCK_EX|LOCK_NB does). */
static int pso_session_active(void)
{
    int fd = open("/home/chiq/pso-menu/.lock", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) != 0;
    if (!busy) flock(fd, LOCK_UN);
    close(fd);
    return busy;
}

static int layer_regions(void)
{
    if (!layer) return -1;
    DFBDisplayLayerDescription ld;
    if (layer->GetDescription(layer, &ld) != DFB_OK)
        return -1;
    return ld.regions;
}

#define LEASE_DIR "/home/chiq/dlid1.d"
#define PSO_LOCK  "/home/chiq/pso-menu/.lock"

/* A lease is "any file in LEASE_DIR whose flock is held by someone".
   We probe by trying LOCK_EX|LOCK_NB ourselves: success means free. */
static int lease_held(void)
{
    DIR *d = opendir(LEASE_DIR);
    if (!d) return 0;
    int held = 0;
    struct dirent *e;
    while ((e = readdir(d)) && !held) {
        if (e->d_name[0] == '.') continue;
        char path[512];
        snprintf(path, sizeof path, "%s/%s", LEASE_DIR, e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        if (flock(fd, LOCK_EX | LOCK_NB) != 0)
            held = 1;
        else
            flock(fd, LOCK_UN);
        close(fd);
    }
    closedir(d);
    return held;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGPIPE, SIG_IGN);

    /* Singleton: a second instance must not race the first on
       coop/config — exit silently. */
    int single = open("/home/chiq/dlidhold.lock",
                      O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (single < 0 || flock(single, LOCK_EX | LOCK_NB))
        return 0;
    mkdir(LEASE_DIR, 0700);

    int a0 = 0;
    char **av = NULL;
    DFBResult r;

    /* DFB may still be coming up when FastLogo runs: retry for ~30 s. */
    for (int i = 0; i < 300 && !stop; i++) {
        r = DirectFBInit(&a0, &av);
        if (r == DFB_OK) {
            r = DirectFBCreate(&dfb);
            if (r == DFB_OK) break;
        }
        usleep(100000);
    }
    if (!dfb) { logline("dlidhold: no dfb"); return 1; }

    if (acquire() != 0) {
        logline("dlidhold: could not take admin");
        /* Keep trying in the broker loop below anyway. */
    } else {
        assert_mode();
        DFBDisplayLayerConfig lc;
        if (layer->GetConfiguration(layer, &lc) == DFB_OK)
            logline("dlidhold: holding dlid1 %dx%d buf=%d",
                    lc.width, lc.height, lc.buffermode);
    }

    int held = (layer != NULL);
    for (;;) {
        if (stop) break;
        int busy = pso_session_active() || lease_held();
        if (held && (busy || layer_regions() > 0)) {
            /* Someone needs the layer: a lease holder or pso session
               (it may take EXCLUSIVE for its resize — fighting our
               admin hold wedged scanout once already), or regions
               appeared. Full release so they can do anything
               (config change, own coop level). */
            layer->Release(layer);
            layer = NULL;
            held = 0;
            logline("dlidhold: yield (%s)",
                    busy ? "lease/pso" : "regions");
        } else if (held) {
            /* Cheap drift check ~4x/s: chicken may flip the mode
               while we are not looking (yield windows). */
            static int tick;
            if (++tick >= 15) { tick = 0; assert_mode(); }
        } else {
            /* Yielded: probe regions through a transient shared handle,
               re-lock as soon as the layer is empty again. */
            IDirectFBDisplayLayer *probe = NULL;
            int regions = -1;
            if (dfb->GetDisplayLayer(dfb, 1, &probe) == DFB_OK && probe) {
                DFBDisplayLayerDescription ld;
                if (probe->GetDescription(probe, &ld) == DFB_OK)
                    regions = ld.regions;
                probe->Release(probe);
            }
            if (!busy && regions == 0 && acquire() == 0) {
                held = 1;
                assert_mode();
                logline("dlidhold: re-locked");
            }
            /* If regions stays >0 while yielded, someone is actively
               using the layer — keep yielding, do not fight. */
        }
        usleep(100000);
    }

    if (layer) {
        /* Best-effort restore on shutdown: leave the layer at its
           stock 1280x720 so nothing is surprised after we exit. */
        layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE);
        DFBDisplayLayerConfig lc;
        if (layer->GetConfiguration(layer, &lc) == DFB_OK) {
            lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
            lc.width = 1280;
            lc.height = 720;
            layer->SetConfiguration(layer, &lc);
        }
        layer->Release(layer);
    }
    dfb->Release(dfb);
    logline("dlidhold: released");
    return 0;
}
