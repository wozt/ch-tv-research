#define _POSIX_C_SOURCE 200809L
#include "audio_alsa.h"
#include "pip.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sound/asound.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define AUDIO_QUEUE_CAPACITY 32
#define AUDIO_PERIOD_FRAMES 1024
#define AUDIO_PERIODS 8

struct audio_packet {
    uint8_t *data;
    size_t bytes;
    uint64_t pts_ms;
    int eos;
};

struct pip_audio {
    int fd;
    unsigned rate;
    unsigned channels;
    unsigned period_frames;
    unsigned periods;
    unsigned buffer_frames;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    struct audio_packet queue[AUDIO_QUEUE_CAPACITY];
    size_t head;
    size_t count;
    int stopping;
    int thread_started;
    int thread_done;
    int write_error;
    uint64_t first_pts_ms;
    int first_pts_valid;
    uint64_t frames_written;
    uint64_t queued_frames;
};

static void set_mask(struct snd_mask *mask, unsigned value)
{
    memset(mask, 0, sizeof(*mask));
    mask->bits[value / 32] = 1U << (value % 32);
}

static void set_interval(struct snd_pcm_hw_params *params, unsigned param,
                         unsigned min, unsigned max)
{
    struct snd_interval *interval = &params->intervals[param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];

    interval->min = min;
    interval->max = max;
    interval->openmin = 0;
    interval->openmax = 0;
    interval->integer = 1;
    interval->empty = 0;
}

static void params_any(struct snd_pcm_hw_params *params)
{
    unsigned index;

    memset(params, 0, sizeof(*params));
    for (index = 0; index < sizeof(params->masks) / sizeof(params->masks[0]); index++)
        memset(&params->masks[index], 0xff, sizeof(params->masks[index]));
    for (index = 0; index < sizeof(params->intervals) / sizeof(params->intervals[0]); index++) {
        params->intervals[index].min = 0;
        params->intervals[index].max = ~0U;
    }
    params->rmask = ~0U;
}

static int configure_hw(struct pip_audio *audio)
{
    struct snd_pcm_hw_params params;
    struct snd_pcm_sw_params sw;
    unsigned frame_bits = audio->channels * 16U;
    unsigned buffer_frames = audio->period_frames * audio->periods;
    unsigned bytes_per_frame = audio->channels * 2U;

    params_any(&params);
    set_mask(&params.masks[SNDRV_PCM_HW_PARAM_ACCESS], SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    set_mask(&params.masks[SNDRV_PCM_HW_PARAM_FORMAT], SNDRV_PCM_FORMAT_S16_LE);
    set_mask(&params.masks[SNDRV_PCM_HW_PARAM_SUBFORMAT], 0);
    set_interval(&params, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 16, 16);
    set_interval(&params, SNDRV_PCM_HW_PARAM_FRAME_BITS, frame_bits, frame_bits);
    set_interval(&params, SNDRV_PCM_HW_PARAM_CHANNELS, audio->channels, audio->channels);
    set_interval(&params, SNDRV_PCM_HW_PARAM_RATE, audio->rate, audio->rate);
    set_interval(&params, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, audio->period_frames, audio->period_frames);
    set_interval(&params, SNDRV_PCM_HW_PARAM_PERIOD_BYTES,
                 audio->period_frames * bytes_per_frame, audio->period_frames * bytes_per_frame);
    set_interval(&params, SNDRV_PCM_HW_PARAM_PERIODS, audio->periods, audio->periods);
    set_interval(&params, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, buffer_frames, buffer_frames);
    set_interval(&params, SNDRV_PCM_HW_PARAM_BUFFER_BYTES,
                 buffer_frames * bytes_per_frame, buffer_frames * bytes_per_frame);
    if (ioctl(audio->fd, SNDRV_PCM_IOCTL_HW_PARAMS, &params) < 0) {
        perror("pip[ERROR]: SNDRV_PCM_IOCTL_HW_PARAMS");
        return PIP_ERR_STATE;
    }
    audio->buffer_frames = buffer_frames;

    memset(&sw, 0, sizeof(sw));
    sw.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
    sw.period_step = 1;
    sw.avail_min = audio->period_frames;
    sw.xfer_align = audio->period_frames;
    sw.start_threshold = audio->period_frames;
    sw.stop_threshold = buffer_frames;
    sw.silence_threshold = 0;
    sw.silence_size = 0;
    sw.boundary = buffer_frames;
    while (sw.boundary * 2UL <= 0x7fffffffUL - buffer_frames)
        sw.boundary *= 2UL;
    sw.proto = 0x2000d;
    sw.tstamp_type = SNDRV_PCM_TSTAMP_TYPE_MONOTONIC;
    /* SW_* env overrides to mimic libasound defaults during experiments. */
    {
        const char *e;
        if ((e = getenv("SW_AVAIL_MIN"))) sw.avail_min = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_XFER_ALIGN"))) sw.xfer_align = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_START_TH"))) sw.start_threshold = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_STOP_TH"))) sw.stop_threshold = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_SIL_TH"))) sw.silence_threshold = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_SIL_SIZE"))) sw.silence_size = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_BOUNDARY"))) sw.boundary = (snd_pcm_uframes_t)strtoul(e, NULL, 0);
        if ((e = getenv("SW_PERIOD_STEP"))) sw.period_step = (unsigned)strtoul(e, NULL, 0);
        if ((e = getenv("SW_TSTMP"))) sw.tstamp_mode = (int)strtoul(e, NULL, 0);
    }
    if (ioctl(audio->fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0) {
        perror("pip[ERROR]: SNDRV_PCM_IOCTL_SW_PARAMS");
        return PIP_ERR_STATE;
    }
    if (ioctl(audio->fd, SNDRV_PCM_IOCTL_PREPARE, 0) < 0) {
        perror("pip[ERROR]: SNDRV_PCM_IOCTL_PREPARE");
        return PIP_ERR_STATE;
    }
    return PIP_OK;
}

static int write_frames(struct pip_audio *audio, const uint8_t *data, size_t frames)
{
    size_t done = 0;

    while (done < frames) {
        struct snd_xferi xfer;

        memset(&xfer, 0, sizeof(xfer));
        xfer.buf = (void *)(data + done * audio->channels * 2U);
        xfer.frames = frames - done;
        if (ioctl(audio->fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xfer) < 0) {
            if (errno == EINTR && pip_stop_requested)
                return PIP_ERR_STATE;
            if (errno == EPIPE || errno == ESTRPIPE) {
                if (ioctl(audio->fd, SNDRV_PCM_IOCTL_PREPARE, 0) == 0)
                    continue;
            }
            perror("pip[ERROR]: SNDRV_PCM_IOCTL_WRITEI_FRAMES");
            return PIP_ERR_STATE;
        }
        if (xfer.result < 0) {
            if (xfer.result == -EPIPE || xfer.result == -ESTRPIPE) {
                if (ioctl(audio->fd, SNDRV_PCM_IOCTL_PREPARE, 0) < 0)
                    return PIP_ERR_STATE;
                continue;
            }
            fprintf(stderr, "pip[ERROR]: ALSA write result %ld\n", (long)xfer.result);
            return PIP_ERR_STATE;
        }
        if (!xfer.result)
            return PIP_ERR_STATE;
        done += (size_t)xfer.result;
        pthread_mutex_lock(&audio->lock);
        audio->frames_written += (uint64_t)xfer.result;
        pthread_mutex_unlock(&audio->lock);
    }
    return PIP_OK;
}

static void *audio_thread_main(void *opaque)
{
    struct pip_audio *audio = opaque;
    int drain = 0;

    /* RT priority: under full video decode+render load a normal-priority
       writer gets starved long enough to empty the ~340 ms DSP buffer ->
       XRUN/restart cycles that sound like slowed, broken audio. FIFO
       keeps the DMA reader fed. PCM_AUDIO_NORT=1 opts out. */
    if (!getenv("PCM_AUDIO_NORT")) {
        struct sched_param sp;
        sp.sched_priority = 45;
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    }

    for (;;) {
        struct audio_packet packet;
        size_t frames;

        pthread_mutex_lock(&audio->lock);
        while (!audio->count && !audio->stopping)
            pthread_cond_wait(&audio->cond, &audio->lock);
        if (!audio->count && audio->stopping) {
            pthread_mutex_unlock(&audio->lock);
            break;
        }
        packet = audio->queue[audio->head];
        audio->head = (audio->head + 1) % AUDIO_QUEUE_CAPACITY;
        audio->count--;
        if (!packet.eos && audio->queued_frames >= packet.bytes / (audio->channels * 2U))
            audio->queued_frames -= packet.bytes / (audio->channels * 2U);
        else if (!packet.eos)
            audio->queued_frames = 0;
        pthread_cond_broadcast(&audio->cond);
        pthread_mutex_unlock(&audio->lock);

        if (audio->stopping && !packet.eos) {
            free(packet.data);
            continue;
        }
        if (packet.eos) {
            drain = 1;
            free(packet.data);
            break;
        }
        if (!packet.data || !packet.bytes) {
            free(packet.data);
            continue;
        }
        pthread_mutex_lock(&audio->lock);
        if (!audio->first_pts_valid) {
            audio->first_pts_ms = packet.pts_ms;
            audio->first_pts_valid = 1;
        }
        pthread_mutex_unlock(&audio->lock);
        frames = packet.bytes / (audio->channels * 2U);
        if (write_frames(audio, packet.data, frames) != PIP_OK) {
            pthread_mutex_lock(&audio->lock);
            audio->write_error = 1;
            pthread_mutex_unlock(&audio->lock);
            free(packet.data);
            break;
        }
        free(packet.data);
    }

    if (drain && !pip_stop_requested)
        ioctl(audio->fd, SNDRV_PCM_IOCTL_DRAIN, 0);
    pthread_mutex_lock(&audio->lock);
    audio->thread_done = 1;
    pthread_cond_broadcast(&audio->cond);
    pthread_mutex_unlock(&audio->lock);
    return NULL;
}

int pip_audio_open(struct pip_audio **out, const char *device,
                   unsigned rate, unsigned channels)
{
    struct pip_audio *audio;

    if (!out || !device || !rate || (channels != 1 && channels != 2))
        return PIP_ERR_ARGUMENT;
    audio = calloc(1, sizeof(*audio));
    if (!audio)
        return PIP_ERR_IO;
    audio->fd = -1;
    audio->rate = rate;
    audio->channels = channels;
    audio->period_frames = AUDIO_PERIOD_FRAMES;
    audio->periods = AUDIO_PERIODS;
    {
        const char *pp = getenv("PCM_PERIODS");
        const char *pf = getenv("PCM_PERIOD");
        if (pp) audio->periods = (unsigned)atoi(pp);
        if (pf) audio->period_frames = (unsigned)atoi(pf);
    }
    audio->fd = open(device, O_RDWR);
    if (audio->fd < 0) {
        perror("pip[ERROR]: open ALSA PCM");
        free(audio);
        return PIP_ERR_UNAVAILABLE;
    }
    if (configure_hw(audio) != PIP_OK) {
        close(audio->fd);
        free(audio);
        return PIP_ERR_STATE;
    }
    pthread_mutex_init(&audio->lock, NULL);
    pthread_cond_init(&audio->cond, NULL);
    if (pthread_create(&audio->thread, NULL, audio_thread_main, audio)) {
        close(audio->fd);
        free(audio);
        return PIP_ERR_STATE;
    }
    audio->thread_started = 1;
    *out = audio;
    pip_logf("INFO", "ALSA PCM open device=%s rate=%u channels=%u period=%u buffer=%u (system volume unchanged)",
             device, rate, channels, audio->period_frames, audio->buffer_frames);
    return PIP_OK;
}

int pip_audio_submit(struct pip_audio *audio, uint8_t *data, size_t bytes,
                     uint64_t pts_ms)
{
    if (!audio || (!data && bytes))
        return PIP_ERR_ARGUMENT;
    pthread_mutex_lock(&audio->lock);
    while (audio->count == AUDIO_QUEUE_CAPACITY && !audio->stopping)
        pthread_cond_wait(&audio->cond, &audio->lock);
    if (audio->stopping || audio->write_error) {
        pthread_mutex_unlock(&audio->lock);
        free(data);
        return PIP_ERR_STATE;
    }
    audio->queue[(audio->head + audio->count) % AUDIO_QUEUE_CAPACITY].data = data;
    audio->queue[(audio->head + audio->count) % AUDIO_QUEUE_CAPACITY].bytes = bytes;
    audio->queue[(audio->head + audio->count) % AUDIO_QUEUE_CAPACITY].pts_ms = pts_ms;
    audio->queue[(audio->head + audio->count) % AUDIO_QUEUE_CAPACITY].eos = 0;
    audio->count++;
    audio->queued_frames += bytes / (audio->channels * 2U);
    pthread_cond_broadcast(&audio->cond);
    pthread_mutex_unlock(&audio->lock);
    return PIP_OK;
}

int pip_audio_finish(struct pip_audio *audio)
{
    if (!audio)
        return PIP_ERR_ARGUMENT;
    pthread_mutex_lock(&audio->lock);
    while (audio->count == AUDIO_QUEUE_CAPACITY && !audio->stopping)
        pthread_cond_wait(&audio->cond, &audio->lock);
    if (!audio->stopping) {
        size_t index = (audio->head + audio->count) % AUDIO_QUEUE_CAPACITY;
        audio->queue[index].data = NULL;
        audio->queue[index].bytes = 0;
        audio->queue[index].pts_ms = 0;
        audio->queue[index].eos = 1;
        audio->count++;
    }
    pthread_cond_broadcast(&audio->cond);
    pthread_mutex_unlock(&audio->lock);
    return PIP_OK;
}

long long pip_audio_clock_ms(struct pip_audio *audio)
{
    struct snd_pcm_status status;
    uint64_t written;
    uint64_t queued;
    uint64_t first_pts;
    long long delay = 0;
    long long played;

    if (!audio)
        return -1;
    pthread_mutex_lock(&audio->lock);
    if (!audio->first_pts_valid) {
        pthread_mutex_unlock(&audio->lock);
        return -1;
    }
    pthread_mutex_unlock(&audio->lock);
    memset(&status, 0, sizeof(status));
    if (ioctl(audio->fd, SNDRV_PCM_IOCTL_STATUS, &status) == 0)
        delay = status.delay;
    pthread_mutex_lock(&audio->lock);
    written = audio->frames_written;
    queued = audio->queued_frames;
    first_pts = audio->first_pts_valid ? audio->first_pts_ms : 0;
    pthread_mutex_unlock(&audio->lock);
    played = (long long)written - delay - (long long)queued;
    if (played < 0)
        played = 0;
    return (long long)first_pts + played * 1000LL / audio->rate;
}

/* Frames actually consumed by the hardware: accepted writes minus the
   frames still sitting in the ALSA ring buffer. Unlike
   pip_audio_clock_ms this ignores the software packet queue, so its
   slope against a wall clock gives the true consumption rate. */
uint64_t pip_audio_played_frames(struct pip_audio *audio)
{
    struct snd_pcm_status status;
    uint64_t written;
    long long delay = 0;

    if (!audio)
        return 0;
    memset(&status, 0, sizeof(status));
    if (ioctl(audio->fd, SNDRV_PCM_IOCTL_STATUS, &status) == 0)
        delay = status.delay;
    pthread_mutex_lock(&audio->lock);
    written = audio->frames_written;
    pthread_mutex_unlock(&audio->lock);
    return written > (uint64_t)delay ? written - (uint64_t)delay : 0;
}

uint64_t pip_audio_written_frames(struct pip_audio *audio)
{
    uint64_t written;

    if (!audio)
        return 0;
    pthread_mutex_lock(&audio->lock);
    written = audio->frames_written;
    pthread_mutex_unlock(&audio->lock);
    return written;
}

unsigned pip_audio_buffer_frames(struct pip_audio *audio)
{
    return audio ? audio->buffer_frames : 0;
}

int pip_audio_is_finished(struct pip_audio *audio)
{
    int done;

    if (!audio)
        return 1;
    pthread_mutex_lock(&audio->lock);
    done = audio->thread_done;
    pthread_mutex_unlock(&audio->lock);
    return done;
}

void pip_audio_close(struct pip_audio *audio)
{
    if (!audio)
        return;
    pthread_mutex_lock(&audio->lock);
    audio->stopping = 1;
    pthread_cond_broadcast(&audio->cond);
    pthread_mutex_unlock(&audio->lock);
    if (audio->thread_started) {
        if (pip_stop_requested && audio->fd >= 0)
            ioctl(audio->fd, SNDRV_PCM_IOCTL_DROP, 0);
        pthread_join(audio->thread, NULL);
    }
    if (audio->fd >= 0) {
        ioctl(audio->fd, SNDRV_PCM_IOCTL_DROP, 0);
        close(audio->fd);
    }
    pthread_mutex_destroy(&audio->lock);
    pthread_cond_destroy(&audio->cond);
    free(audio);
}
