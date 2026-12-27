#define _POSIX_C_SOURCE 200809L
#include "pip.h"
#include "audio_alsa.h"

#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STREAM_MAGIC 0x31504843U
#define STREAM_HEADER_BYTES 24U
#define STREAM_TYPE_VIDEO_CONFIG 1U
#define STREAM_TYPE_AUDIO_CONFIG 2U
#define STREAM_TYPE_VIDEO 3U
#define STREAM_TYPE_AUDIO 4U
#define STREAM_TYPE_EOS 5U
#define STREAM_MAX_PAYLOAD (32U * 1024U * 1024U)

volatile sig_atomic_t pip_stop_requested;

struct stream_header {
    uint32_t type;
    uint64_t pts_ms;
    uint32_t length;
    uint32_t flags;
};

struct player_options {
    struct pip_config render;
    const char *stream_path;
    const char *audio_device;
    int no_audio;
};

static double monotonic_seconds(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now))
        return 0.0;
    return (double)now.tv_sec + (double)now.tv_nsec / 1000000000.0;
}

static void on_signal(int signal_number)
{
    (void)signal_number;
    pip_stop_requested = 1;
}

static void install_signal_handlers(void)
{
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
}

static uint32_t load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t load_le64(const uint8_t *p)
{
    return (uint64_t)load_le32(p) | ((uint64_t)load_le32(p + 4) << 32);
}

static int read_exact(FILE *stream, uint8_t *data, size_t bytes)
{
    size_t done = 0;

    while (done < bytes) {
        size_t got = fread(data + done, 1, bytes - done, stream);

        if (got) {
            done += got;
            continue;
        }
        if (pip_stop_requested)
            return PIP_ERR_STATE;
        if (ferror(stream) && errno == EINTR) {
            clearerr(stream);
            continue;
        }
        if (feof(stream) && !done)
            return 1;
        return PIP_ERR_IO;
    }
    return PIP_OK;
}

static int read_stream_header(FILE *stream, struct stream_header *header)
{
    uint8_t raw[STREAM_HEADER_BYTES];
    int result = read_exact(stream, raw, sizeof(raw));

    if (result != PIP_OK)
        return result;
    if (load_le32(raw) != STREAM_MAGIC)
        return PIP_ERR_FORMAT;
    header->type = load_le32(raw + 4);
    header->pts_ms = load_le64(raw + 8);
    header->length = load_le32(raw + 16);
    header->flags = load_le32(raw + 20);
    if (header->length > STREAM_MAX_PAYLOAD)
        return PIP_ERR_FORMAT;
    return PIP_OK;
}

static void sleep_ms(unsigned milliseconds)
{
    while (milliseconds && !pip_stop_requested) {
        unsigned chunk = milliseconds > 5U ? 5U : milliseconds;
        struct timespec delay;

        delay.tv_sec = 0;
        delay.tv_nsec = (long)chunk * 1000000L;
        nanosleep(&delay, NULL);
        milliseconds -= chunk;
    }
}

static void print_usage(const char *argv0)
{
    printf("Usage: %s [options] [stream-file]\n", argv0);
    puts("Play a CHP1 muxed I420/PCM stream in the PiP overlay. Default input is stdin.");
    puts("  --x PX --y PX             Overlay position");
    puts("  --width PX --height PX    Overlay dimensions");
    puts("  --audio-device PATH       ALSA PCM playback node (default /dev/snd/pcmC0D1p)");
    puts("  --no-audio                Disable audio output");
    puts("  --opacity 0..255          Overlay opacity (default 255)");
    puts("  --help                    Show this help");
}

static int parse_options(struct player_options *options, int argc, char **argv)
{
    static const struct option long_options[] = {
        {"x", required_argument, NULL, 'x'},
        {"y", required_argument, NULL, 'y'},
        {"width", required_argument, NULL, 'w'},
        {"height", required_argument, NULL, 'h'},
        {"audio-device", required_argument, NULL, 'a'},
        {"no-audio", no_argument, NULL, 'A'},
        {"opacity", required_argument, NULL, 'o'},
        {"help", no_argument, NULL, '?'},
        {NULL, 0, NULL, 0},
    };
    int value;

    pip_config_defaults(&options->render);
    options->stream_path = "-";
    options->audio_device = "/dev/snd/pcmC0D1p";
    options->no_audio = 0;
    while ((value = getopt_long(argc, argv, "x:y:w:h:a:Ao:?", long_options, NULL)) != -1) {
        long parsed;
        char *end = NULL;

        switch (value) {
        case 'x':
        case 'y':
        case 'w':
        case 'h':
            parsed = strtol(optarg, &end, 10);
            if (!optarg[0] || *end || parsed < 0 || parsed > INT_MAX)
                return PIP_ERR_ARGUMENT;
            if (value == 'x') options->render.x = (int)parsed;
            else if (value == 'y') options->render.y = (int)parsed;
            else if (value == 'w') options->render.width = (int)parsed;
            else options->render.height = (int)parsed;
            break;
        case 'a': options->audio_device = optarg; break;
        case 'A': options->no_audio = 1; break;
        case 'o':
            parsed = strtol(optarg, &end, 10);
            if (!optarg[0] || *end || parsed < 0 || parsed > 255)
                return PIP_ERR_ARGUMENT;
            options->render.opacity = (unsigned)parsed;
            break;
        case '?': return PIP_ERR_ARGUMENT;
        default: return PIP_ERR_ARGUMENT;
        }
    }
    if (optind + 1 < argc)
        return PIP_ERR_ARGUMENT;
    if (optind < argc)
        options->stream_path = argv[optind];
    if (!options->render.width || !options->render.height)
        return PIP_ERR_ARGUMENT;
    return PIP_OK;
}

int main(int argc, char **argv)
{
    struct player_options options;
    struct pip_renderer renderer;
    struct pip_audio *audio = NULL;
    FILE *input = NULL;
    uint8_t *payload = NULL;
    uint8_t *video_payload = NULL;
    size_t video_payload_capacity = 0;
    unsigned video_width = 0;
    unsigned video_height = 0;
    unsigned fps_num = 15;
    unsigned fps_den = 1;
    unsigned audio_rate = 48000;
    unsigned audio_channels = 2;
    enum pip_yuv_matrix matrix = PIP_YUV_BT601;
    enum pip_yuv_range range = PIP_YUV_LIMITED_RANGE;
    double first_video_time = 0.0;
    uint64_t first_video_pts = 0;
    int have_video_time = 0;
    unsigned frames_shown = 0;
    unsigned frames_dropped = 0;
    long drop_late_ms = 500;
    {
        const char *drop_env = getenv("PIP_DROP_LATE_MS");
        if (drop_env && atoi(drop_env) > 0)
            drop_late_ms = atoi(drop_env);
    }
    long long min_delta = 0, max_delta = 0;
    double draw_total = 0, draw_max = 0;
    unsigned fallback_frames = 0;
    uint64_t audio_bytes = 0;
    double stats_start;
    int result = PIP_OK;
    int eof = 0;

    if (parse_options(&options, argc, argv) != PIP_OK) {
        print_usage(argv[0]);
        return PIP_ERR_ARGUMENT;
    }
    install_signal_handlers();
    if (!strcmp(options.stream_path, "-")) {
        input = stdin;
    } else {
        input = fopen(options.stream_path, "rb");
        if (!input) {
            perror("pip[ERROR]: open stream");
            return PIP_ERR_IO;
        }
    }

    memset(&renderer, 0, sizeof(renderer));
    /* Bound the Mali command queue: without glFinish the GPU falls behind at
       high input rates and unexecuted commands pile up in kernel memory until
       the driver wedges (observed as a D-state msleep deadlock). */
    result = pip_renderer_open(&renderer, &options.render);
    renderer.finish_each_frame = getenv("PIP_GL_FINISH") ? 1 : 0;
    if (result == PIP_OK)
        result = pip_renderer_egl_open(&renderer);
    if (result != PIP_OK)
        goto done;

    if (!options.no_audio) {
        int audio_result = pip_audio_open(&audio, options.audio_device, audio_rate, audio_channels);
        if (audio_result != PIP_OK) {
            pip_log("ERROR", "audio output unavailable; continuing video-only");
            audio = NULL;
        }
    }

    pip_log("INFO", "PIPLAY waiting for muxed I420/PCM stream");
    stats_start = monotonic_seconds();
    while (!pip_stop_requested && !eof) {
        struct stream_header header;
        int read_result = read_stream_header(input, &header);

        if (read_result == 1) {
            eof = 1;
            break;
        }
        if (read_result != PIP_OK) {
            if (!pip_stop_requested)
                pip_logf("ERROR", "stream header read failed status=%d", read_result);
            result = read_result == PIP_ERR_FORMAT ? PIP_ERR_FORMAT : result;
            break;
        }
        uint8_t *packet = NULL;

        free(payload);
        payload = NULL;
        if (header.length) {
            if (header.type == STREAM_TYPE_VIDEO) {
                if (header.length > video_payload_capacity) {
                    uint8_t *next = realloc(video_payload, header.length);
                    if (!next) {
                        result = PIP_ERR_IO;
                        break;
                    }
                    video_payload = next;
                    video_payload_capacity = header.length;
                }
                packet = video_payload;
            } else {
                payload = malloc(header.length);
                if (!payload) {
                    result = PIP_ERR_IO;
                    break;
                }
                packet = payload;
            }
            read_result = read_exact(input, packet, header.length);
            if (read_result != PIP_OK) {
                if (!pip_stop_requested)
                    pip_logf("ERROR", "stream payload read failed status=%d", read_result);
                result = read_result;
                break;
            }
        }

        if (header.type == STREAM_TYPE_VIDEO_CONFIG) {
            if (header.length < 24) {
                result = PIP_ERR_FORMAT;
                break;
            }
            video_width = load_le32(packet);
            video_height = load_le32(packet + 4);
            fps_num = load_le32(packet + 8);
            fps_den = load_le32(packet + 12);
            matrix = load_le32(packet + 16) ? PIP_YUV_BT709 : PIP_YUV_BT601;
            range = load_le32(packet + 20) ? PIP_YUV_LIMITED_RANGE : PIP_YUV_FULL_RANGE;
            if (!video_width || !video_height || (video_width & 1) || (video_height & 1) || !fps_num || !fps_den) {
                result = PIP_ERR_FORMAT;
                break;
            }
            pip_logf("INFO", "PIPLAY video=%ux%u fps=%u/%u matrix=%s range=%s",
                     video_width, video_height, fps_num, fps_den,
                     matrix == PIP_YUV_BT709 ? "BT.709" : "BT.601",
                     range == PIP_YUV_LIMITED_RANGE ? "limited" : "full");
        } else if (header.type == STREAM_TYPE_AUDIO_CONFIG) {
            if (header.length < 16) {
                result = PIP_ERR_FORMAT;
                break;
            }
            audio_rate = load_le32(packet);
            audio_channels = load_le32(packet + 4);
            pip_logf("INFO", "PIPLAY audio=%u Hz channels=%u", audio_rate, audio_channels);
            if (audio && (audio_rate != 48000 || audio_channels != 2)) {
                pip_log("ERROR", "unsupported stream audio format; expected s16le 48000 Hz stereo");
                result = PIP_ERR_FORMAT;
                break;
            }
        } else if (header.type == STREAM_TYPE_AUDIO) {
            if (audio && packet && header.length) {
                audio_bytes += header.length;
                if (pip_audio_submit(audio, packet, header.length, header.pts_ms) == PIP_OK)
                    payload = NULL;
            }
        } else if (header.type == STREAM_TYPE_VIDEO) {
            size_t expected;
            struct pip_i420_frame frame;
            long long clock_ms = -1;
            long long delta_ms = 0;
            double now;

            if (!video_width || !video_height || video_width > UINT_MAX / video_height) {
                result = PIP_ERR_FORMAT;
                break;
            }
            expected = (size_t)video_width * video_height * 3U / 2U;
            if (header.length != expected || !packet) {
                result = PIP_ERR_FORMAT;
                break;
            }
            now = monotonic_seconds();
            if (!have_video_time) {
                have_video_time = 1;
                first_video_time = now;
                first_video_pts = header.pts_ms;
            }
            if (audio)
                clock_ms = pip_audio_clock_ms(audio);
            if (clock_ms < 0) {
                fallback_frames++;
                clock_ms = (long long)first_video_pts +
                           (long long)((now - first_video_time) * 1000.0);
            }
            delta_ms = (long long)header.pts_ms - clock_ms;
            if (!(frames_shown + frames_dropped) || delta_ms < min_delta) min_delta = delta_ms;
            if (!(frames_shown + frames_dropped) || delta_ms > max_delta) max_delta = delta_ms;
            if (delta_ms < -drop_late_ms) {
                frames_dropped++;
            } else {
                size_t luma = (size_t)video_width * video_height;
                size_t chroma = luma / 4U;

                memset(&frame, 0, sizeof(frame));
                frame.y = packet;
                frame.u = packet + luma;
                frame.v = packet + luma + chroma;
                frame.width = video_width;
                frame.height = video_height;
                frame.y_pitch = video_width;
                frame.chroma_pitch = video_width / 2U;
                frame.matrix = matrix;
                frame.range = range;
                double draw_start = monotonic_seconds();
                result = pip_renderer_draw_i420(&renderer, &frame);
                if (result != PIP_OK)
                    break;
                double draw_ms = (monotonic_seconds() - draw_start) * 1000.0;
                draw_total += draw_ms;
                if (draw_ms > draw_max) draw_max = draw_ms;
                frames_shown++;
            }
            if (monotonic_seconds() - stats_start >= 1.0) {
                pip_logf("INFO", "PIPLAY shown=%u dropped=%u audio=%llu bytes clock=%lld ms delta=%lld ms",
                         frames_shown, frames_dropped, (unsigned long long)audio_bytes,
                         clock_ms, delta_ms);
                pip_logf("INFO", "PIPLAY_STAGE t_ms=%.0f upload_ms=%.2f render_ms=%.2f swap_ms=%.2f",
                         now * 1000.0, renderer.last_stats.upload_seconds * 1000.0,
                         renderer.last_stats.render_seconds * 1000.0, renderer.last_stats.swap_seconds * 1000.0);
                stats_start = monotonic_seconds();
            }
        } else if (header.type == STREAM_TYPE_EOS) {
            pip_log("INFO", "PIPLAY end-of-stream marker received");
            eof = 1;
        } else {
            pip_logf("ERROR", "unknown stream packet type %u", header.type);
            result = PIP_ERR_FORMAT;
            break;
        }
    }

    if (pip_stop_requested)
        pip_log("INFO", "PIPLAY interrupted; releasing audio, EGL, and DirectFB resources");
    if (audio) {
        if (eof && !pip_stop_requested) {
            pip_audio_finish(audio);
            while (!pip_audio_is_finished(audio) && !pip_stop_requested)
                sleep_ms(10);
        }
        pip_audio_close(audio);
    }

done:
    free(payload);
    free(video_payload);
    if (input && input != stdin)
        fclose(input);
    pip_renderer_close(&renderer);
    pip_logf("INFO", "PIPLAY_STATS min_delta_ms=%lld max_delta_ms=%lld fallback_frames=%u mean_draw_ms=%.2f max_draw_ms=%.2f",
             min_delta, max_delta, fallback_frames, frames_shown ? draw_total / frames_shown : 0.0, draw_max);
    pip_logf("INFO", "PIPLAY exit shown=%u dropped=%u status=%d", frames_shown, frames_dropped, result);
    return pip_stop_requested ? PIP_OK : result;
}
