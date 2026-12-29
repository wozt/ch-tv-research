/* Minimal s16le PCM player: reads raw PCM from stdin and feeds the ALSA
   queue used by the PiP player. Usage: pcmplay DEVICE RATE CHANNELS < pcm */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <math.h>
#include "pip.h"
#include "audio_alsa.h"

volatile sig_atomic_t pip_stop_requested;
#include <signal.h>

static unsigned long long mono_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}

/* ---------------- streaming ASRC ----------------
   The mad_pcm device consumes ~8-11% slower than the requested rate and
   the rate drifts with load/video mode. PCM_ASRC=1 resamples the input
   (RATE Hz s16le) to the *measured* consumption rate: frames accepted by
   ALSA per wall second in steady state. The estimate uses
   pip_audio_written_frames over ~3 s windows; cubic interpolation keeps
   the audio clean while the ratio tracks. */

#define RING_FRAMES 65536          /* input frames buffered */
#define OUT_PACKET   4096          /* output frames per submit */

struct asrc {
    struct pip_audio *audio;
    unsigned channels, in_rate;
    int16_t *ring;                /* interleaved; ring[i] = frame base+i */
    size_t len;                   /* valid frames in ring */
    uint64_t base;                /* absolute index of ring[0] */
    double phase;                 /* absolute input-frame read position */
    double step;                  /* input frames per output frame */
    double c_est;
    int eof;
};

/* Cubic Catmull-Rom sample at absolute fractional frame position pos. */
static int16_t cubic_sample(const struct asrc *a, double pos, unsigned ch)
{
    long i1 = (long)floor(pos);
    double f = pos - (double)i1;
    long lo = (long)a->base, hi = (long)(a->base + a->len) - 1;
    long t[4];
    double y[4];
    t[0] = i1 - 1; t[1] = i1; t[2] = i1 + 1; t[3] = i1 + 2;
    for (int k = 0; k < 4; k++) {
        if (t[k] < lo) t[k] = lo;
        if (t[k] > hi) t[k] = hi;
        y[k] = a->ring[(t[k] - (long)a->base) * a->channels + ch];
    }
    double v = 0.5 * (2.0 * y[1] +
                      (-y[0] + y[2]) * f +
                      (2.0 * y[0] - 5.0 * y[1] + 4.0 * y[2] - y[3]) * f * f +
                      (-y[0] + 3.0 * y[1] - 3.0 * y[2] + y[3]) * f * f * f);
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

/* One non-blocking-ish stdin read into the ring tail. */
static void ring_feed(struct asrc *a)
{
    if (a->eof || a->len >= RING_FRAMES) return;
    size_t want = (RING_FRAMES - a->len) * a->channels * sizeof(int16_t);
    if (want > 65536) want = 65536;
    want &= ~(size_t)(a->channels * sizeof(int16_t) - 1);
    ssize_t r = read(0, a->ring + a->len * a->channels, want);
    if (r <= 0) a->eof = 1;
    else a->len += (size_t)r / (a->channels * sizeof(int16_t));
}

/* Drop ring frames that are entirely behind the read position. */
static void ring_gc(struct asrc *a)
{
    if (a->phase - 4.0 <= (double)a->base) return;
    size_t drop = (size_t)(a->phase - 4.0 - (double)a->base);
    if (drop > a->len) drop = a->len;
    memmove(a->ring, a->ring + drop * a->channels,
            (a->len - drop) * a->channels * sizeof(int16_t));
    a->base += drop;
    a->len -= drop;
}

static int asrc_run(struct pip_audio *audio, unsigned in_rate, unsigned channels)
{
    struct asrc a;
    memset(&a, 0, sizeof(a));
    a.audio = audio;
    a.channels = channels;
    a.in_rate = in_rate;
    a.ring = malloc((size_t)RING_FRAMES * channels * sizeof(int16_t));
    if (!a.ring) return 1;
    a.c_est = getenv("PCM_C0") ? atof(getenv("PCM_C0")) : 41000.0;
    a.step = (double)in_rate / a.c_est;
    int stat = getenv("PCM_STAT") != NULL;
    uint64_t out_total = 0;
    unsigned stat_n = 0;

    /* Consumption tracker: pip_audio_played_frames is the true hardware
       drain counter (accepted writes minus ALSA ring delay). It advances
       in ~buffer-sized bursts, so a least-squares slope over a sliding
       ~4 s window gives a clean rate estimate. c_est is then low-passed
       toward it so the resample ratio slews instead of jumping. */
#define SLOPE_N 96
    static unsigned long long sh_t[SLOPE_N];
    static double sh_f[SLOPE_N];
    int sh_n = 0, sh_head = 0, tracking = 0;

    for (;;) {
        /* Top up input while there is ring space. */
        if (!a.eof && a.len < RING_FRAMES) ring_feed(&a);
        /* Need 3 frames of lookahead beyond phase to interpolate. */
        if ((double)(a.base + a.len) < a.phase + 3.0) {
            if (a.eof) break;
            /* Ring full but starved: cannot happen once gc runs, but if it
               does, produce nothing and retry after gc. */
            if (a.len >= RING_FRAMES) { ring_gc(&a); continue; }
            continue;
        }
        uint8_t *packet = malloc((size_t)OUT_PACKET * channels * 2);
        if (!packet) { free(a.ring); return 1; }
        unsigned produced = 0;
        while (produced < OUT_PACKET &&
               (double)(a.base + a.len) > a.phase + 1.0) {
            for (unsigned c = 0; c < channels; c++)
                ((int16_t *)packet)[produced * channels + c] =
                    cubic_sample(&a, a.phase, c);
            a.phase += a.step;
            produced++;
            out_total++;
        }
        ring_gc(&a);
        /* Track consumption once the queue + ALSA ring are full: only
           then does the writer block and played_frames reflect the pure
           drain rate. */
        if (!tracking && pip_audio_written_frames(audio) > 140000)
            tracking = 1;
        if (tracking) {
            unsigned long long now = mono_us();
            sh_t[sh_head] = now;
            sh_f[sh_head] = (double)pip_audio_played_frames(audio);
            sh_head = (sh_head + 1) % SLOPE_N;
            if (sh_n < SLOPE_N) sh_n++;
            if (sh_n >= 48) {
                double mt = 0, mf = 0;
                for (int i = 0; i < sh_n; i++) {
                    /* ring is unordered; indices 0..sh_n-1 are the
                       OLDEST sh_n entries only while not yet wrapped.
                       After wrap the set is still all valid samples. */
                    mt += (double)sh_t[i];
                    mf += sh_f[i];
                }
                mt /= sh_n; mf /= sh_n;
                double num = 0, den = 0;
                for (int i = 0; i < sh_n; i++) {
                    double dt = (double)sh_t[i] - mt;
                    num += dt * (sh_f[i] - mf);
                    den += dt * dt;
                }
                if (den > 0) {
                    double c_inst = num / den * 1e6; /* frames per second */
                    if (c_inst > 30000.0 && c_inst < 60000.0) {
                        a.c_est += (c_inst - a.c_est) * 0.08;
                        a.step = (double)in_rate / a.c_est;
                    }
                }
            }
        }
        if (stat && (++stat_n % 32) == 0)
            fprintf(stderr, "ASRC %llu out=%llu cest=%.0f played=%llu\n",
                    mono_us(), (unsigned long long)out_total, a.c_est,
                    (unsigned long long)pip_audio_played_frames(audio));
        size_t bytes = (size_t)produced * channels * 2;
        /* pts tracks consumed INPUT content time: output frames x step
           input frames each, over in_rate. */
        uint64_t pts_ms = (uint64_t)(out_total * a.step * 1000.0 / in_rate);
        if (pip_audio_submit(audio, packet, bytes, pts_ms) != PIP_OK) {
            free(a.ring);
            return 1;
        }
    }
    free(a.ring);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: pcmplay DEVICE RATE CHANNELS < pcm\n");
        return 2;
    }
    const char *device = argv[1];
    unsigned rate = (unsigned)atoi(argv[2]);
    unsigned channels = (unsigned)atoi(argv[3]);
    struct pip_audio *audio = NULL;
    if (pip_audio_open(&audio, device, rate, channels) != PIP_OK)
        return 1;
    /* PCM_GATE=path: block on a fifo byte after ALSA open so the caller
       can align playback start with the video first frame. */
    const char *gate = getenv("PCM_GATE");
    int dbg = getenv("PCM_DEBUG") != NULL;
    if (dbg) fprintf(stderr, "PCMDBG gate_open t=%llu path=%s\n", mono_us(), gate ? gate : "-");
    if (gate) {
        int g = open(gate, O_RDONLY);
        if (dbg) fprintf(stderr, "PCMDBG gate_fd=%d t=%llu\n", g, mono_us());
        if (g >= 0) {
            char b;
            ssize_t rr = read(g, &b, 1);
            if (dbg) fprintf(stderr, "PCMDBG gate_read ret=%zd t=%llu\n", rr, mono_us());
            close(g);
        }
    }
    if (dbg) fprintf(stderr, "PCMDBG gate_passed t=%llu\n", mono_us());
    /* PCM_START_DELAY_US: extra delay after the gate before feeding PCM.
       The video first frame is displayed ~1-3 vsyncs after OMX_FIRST and
       the audio path has its own buffer-fill latency; this trims the
       residual A/V offset. */
    {
        const char *d = getenv("PCM_START_DELAY_US");
        if (d) usleep((useconds_t)atoi(d));
    }
    const char *asrc_env = getenv("PCM_ASRC");
    if (asrc_env && strcmp(asrc_env, "0")) {
        int rc = asrc_run(audio, rate, channels);
        pip_audio_finish(audio);
        while (!pip_audio_is_finished(audio))
            usleep(50000);
        pip_audio_close(audio);
        return rc;
    }
    /* PCM_MEASURE=1: fill the ALSA ring with silence, stop feeding, then
       sample played_frames over ~6 s. With no new writes accepted, the
       slope of played frames vs wall time IS the pure hardware
       consumption rate — independent of our write path. */
    if (getenv("PCM_MEASURE")) {
        size_t bytes = (size_t)rate * channels * 2U * 10U; /* 10 s */
        uint8_t *sil = calloc(1, bytes);
        if (!sil) return 1;
        if (pip_audio_submit(audio, sil, bytes, 0) != PIP_OK) return 1;
        pip_audio_finish(audio);
        /* wait for the writer thread to fill the ring, then sample:
           played = written - delay grows at the pure drain rate while
           the ring stays full (10 s of content >> 6 s window). */
        usleep(1500000);
        uint64_t f0 = pip_audio_played_frames(audio);
        unsigned long long t0 = mono_us();
        for (int i = 0; i < 50; i++) {
            usleep(100000);
            uint64_t f = pip_audio_played_frames(audio);
            unsigned long long t = mono_us();
            fprintf(stderr, "MEAS %llu played=%llu rate=%.1f\n",
                    t, (unsigned long long)f,
                    (double)(f - f0) / ((double)(t - t0) / 1e6));
        }
        pip_audio_close(audio);
        return 0;
    }
    unsigned long long pts_units = 0;
    unsigned stat_n = 0;
    /* Packet size matters: the mad_pcm HAL refuses ops->write when the
       DSP buffer would exceed its high-water mark and the caller retries
       every 1 ms. Small writes (like alsasink's ~2-4 KB periods) almost
       never hit the threshold; big 16 KB bursts stall. */
    size_t pkt_bytes = 4096;
    {
        const char *ps = getenv("PCM_PKT");
        if (ps) pkt_bytes = (size_t)atoi(ps);
    }
    for (;;) {
        uint8_t *packet = malloc(pkt_bytes);
        if (!packet) { pip_audio_close(audio); return 1; }
        size_t got = 0;
        while (got < pkt_bytes) {
            ssize_t r = read(0, packet + got, pkt_bytes - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        if (!got) {
            free(packet);
            break;
        }
        unsigned frames = (unsigned)(got / (channels * 2U));
        uint64_t pts_ms = pts_units * 1000ULL / rate;
        pts_units += frames;
        /* PCM_PACE=1: submit at wall-clock content rate (like mux-inst)
           instead of flooding the queue — tests whether burst writes
           throttle the mad_pcm drain. */
        if (getenv("PCM_PACE")) {
            unsigned long long when = pts_units * 1000000ULL / rate;
            for (;;) {
                unsigned long long t = mono_us();
                if (t >= when) break;
                if (when - t > 20000) usleep(5000);
                else usleep(500);
            }
        }
        if (pip_audio_submit(audio, packet, got, pts_ms) != PIP_OK) {
            pip_audio_close(audio);
            return 1;
        }
        /* PCM_STAT=1: log wall time vs played position so the real
           consumption rate of the mad_pcm device can be measured. */
        if (getenv("PCM_STAT") && (++stat_n % 8) == 0)
            fprintf(stderr, "PCMSTAT %llu %llu\n", mono_us(),
                    (unsigned long long)pip_audio_played_frames(audio));
    }
    pip_audio_finish(audio);
    while (!pip_audio_is_finished(audio))
        usleep(50000);
    pip_audio_close(audio);
    return 0;
}
