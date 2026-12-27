#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define STREAM_MAGIC 0x31504843U
#define STREAM_TYPE_VIDEO_CONFIG 1U
#define STREAM_TYPE_AUDIO_CONFIG 2U
#define STREAM_TYPE_VIDEO 3U
#define STREAM_TYPE_AUDIO 4U
#define STREAM_TYPE_EOS 5U

#define AUDIO_RATE 48000U
#define AUDIO_CHANNELS 2U
#define AUDIO_BYTES_PER_SAMPLE 2U
#define AUDIO_CHUNK_SAMPLES 1024U
#define AUDIO_CHUNK_BYTES (AUDIO_CHUNK_SAMPLES * AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE)

struct child_stream {
    pid_t pid;
    int fd;
    int eof;
    int failed;
    uint8_t *buffer;
    size_t start;
    size_t length;
    size_t capacity;
    uint64_t units;
};

static void put_le32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void put_le64(uint8_t *p, uint64_t value)
{
    put_le32(p, (uint32_t)value);
    put_le32(p + 4, (uint32_t)(value >> 32));
}


static uint64_t monotonic_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now))
        return 0;
    return (uint64_t)now.tv_sec * 1000ULL + (uint64_t)now.tv_nsec / 1000000ULL;
}

static int write_all(int fd, const void *data, size_t bytes)
{
    const uint8_t *cursor = data;

    while (bytes) {
        ssize_t written = write(fd, cursor, bytes);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        cursor += written;
        bytes -= (size_t)written;
    }
    return 0;
}

static int emit_packet(uint32_t type, uint64_t pts_ms, const void *payload, uint32_t length)
{
    uint8_t header[24];

    put_le32(header, STREAM_MAGIC);
    put_le32(header + 4, type);
    put_le64(header + 8, pts_ms);
    put_le32(header + 16, length);
    put_le32(header + 20, 0);
    if (write_all(STDOUT_FILENO, header, sizeof(header)) < 0)
        return -1;
    if (length && write_all(STDOUT_FILENO, payload, length) < 0)
        return -1;
    return 0;
}

static void free_stream(struct child_stream *stream)
{
    free(stream->buffer);
    stream->buffer = NULL;
    stream->start = 0;
    stream->length = 0;
    stream->capacity = 0;
}

static void close_stream(struct child_stream *stream)
{
    if (stream->fd >= 0) {
        close(stream->fd);
        stream->fd = -1;
    }
}

static void terminate_stream(struct child_stream *stream)
{
    int status;

    close_stream(stream);
    if (stream->pid > 0) {
        if (waitpid(stream->pid, &status, WNOHANG) == 0) {
            kill(stream->pid, SIGTERM);
            for (int i = 0; i < 20; i++) {
                if (waitpid(stream->pid, &status, WNOHANG) != 0)
                    break;
                usleep(50000);
            }
            if (waitpid(stream->pid, &status, WNOHANG) == 0) {
                kill(stream->pid, SIGKILL);
                waitpid(stream->pid, &status, 0);
            }
        }
        stream->pid = -1;
    }
}

static pid_t spawn_output(char *const argv[], int *out_fd)
{
    int pipefd[2];
    pid_t pid;

    if (pipe(pipefd) < 0)
        return -1;
    pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }
    if (!pid) {
        int nullfd = open("/dev/null", O_RDONLY);

        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0)
            _exit(127);
        close(pipefd[1]);
        if (nullfd >= 0) {
            dup2(nullfd, STDIN_FILENO);
            close(nullfd);
        }
        execvp(argv[0], argv);
        fprintf(stderr, "tvmp4mux: exec %s failed: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    close(pipefd[1]);
    *out_fd = pipefd[0];
    return pid;
}

static int append_bytes(struct child_stream *stream, const uint8_t *data, size_t bytes)
{
    if (stream->start && stream->start + stream->length + bytes > stream->capacity) {
        memmove(stream->buffer, stream->buffer + stream->start, stream->length);
        stream->start = 0;
    }
    if (stream->length + bytes > stream->capacity) {
        size_t capacity = stream->capacity ? stream->capacity : 65536;
        uint8_t *next;

        while (capacity < stream->length + bytes)
            capacity *= 2;
        next = realloc(stream->buffer, capacity);
        if (!next)
            return -1;
        stream->buffer = next;
        stream->capacity = capacity;
    }
    memcpy(stream->buffer + stream->start + stream->length, data, bytes);
    stream->length += bytes;
    return 0;
}

static size_t audio_packet_bytes(const struct child_stream *audio)
{
    if (audio->length >= AUDIO_CHUNK_BYTES)
        return AUDIO_CHUNK_BYTES;
    if (audio->eof && audio->length >= 4)
        return audio->length & ~(size_t)3;
    return 0;
}

static int video_packet_ready(const struct child_stream *video, size_t frame_bytes)
{
    return video->length >= frame_bytes;
}

static void consume(struct child_stream *stream, size_t bytes)
{
    stream->start += bytes;
    stream->length -= bytes;
    if (!stream->length)
        stream->start = 0;
}

static uint8_t *stream_data(struct child_stream *stream)
{
    return stream->buffer + stream->start;
}

static int read_ready_stream(struct child_stream *stream)
{
    uint8_t data[65536];

    for (;;) {
        ssize_t got = read(stream->fd, data, sizeof(data));
        if (got > 0) {
            if (append_bytes(stream, data, (size_t)got) < 0) {
                fprintf(stderr, "tvmp4mux: out of memory\n");
                return -1;
            }
            if ((size_t)got < sizeof(data))
                return 0;
            continue;
        }
        if (!got) {
            stream->eof = 1;
            close_stream(stream);
            return 0;
        }
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return 0;
        fprintf(stderr, "tvmp4mux: pipe read failed: %s\n", strerror(errno));
        stream->failed = 1;
        return -1;
    }
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "Usage: %s INPUT WIDTH HEIGHT FPS [options]\n"
            "Mux an MP4 into the CHP1 stream consumed by pipplay.\n"
            "The default assumes the input already matches WIDTHxHEIGHT@FPS.\n"
            "  --scale            ask ffmpeg to scale/fps-convert to the declared format\n"
            "  --video-stdin      read decoded I420 from stdin, audio from INPUT\n"
            "  --audio-duration S limit audio for a short external video test\n"
            "  --volume-db VALUE  software PCM gain (default -5)\n"
            "  --audio-lead-ms MS audio packets may lead video by this much (default 170)\n"
            "  --matrix 601|709   YUV conversion matrix metadata (default 709)\n"
            "  --full-range       mark video as full range (default limited)\n",
            argv0);
}

int main(int argc, char **argv)
{
    const char *input;
    const char *volume_db = "-5";
    long width_long;
    long height_long;
    long fps_long;
    unsigned width;
    unsigned height;
    unsigned fps;
    unsigned matrix709 = 1;
    unsigned limited_range = 1;
    int scale = 0;
    unsigned audio_lead_ms = 170;
    uint64_t max_late_ms = 0, max_write_ms = 0;
    int result = 1;
    struct child_stream video = {.pid = -1, .fd = -1};
    struct child_stream audio = {.pid = -1, .fd = -1};
    size_t frame_bytes;
    uint8_t video_config[24];
    uint8_t audio_config[16];
    char width_text[32];
    char height_text[32];
    char fps_text[32];
    char rate_text[32];
    char volume_text[96];
    char filter_text[128];

    int video_stdin = 0;
    char *audio_duration = NULL;
    if (argc < 5) {
        usage(argv[0]);
        return 2;
    }
    input = argv[1];
    width_long = strtol(argv[2], NULL, 10);
    height_long = strtol(argv[3], NULL, 10);
    fps_long = strtol(argv[4], NULL, 10);
    for (int i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--video-stdin")) {
            video_stdin = 1;
        } else if (!strcmp(argv[i], "--audio-duration") && i + 1 < argc) {
            audio_duration = argv[++i];
        } else if (!strcmp(argv[i], "--scale")) {
            scale = 1;
        } else if (!strcmp(argv[i], "--volume-db") && i + 1 < argc) {
            volume_db = argv[++i];
        } else if (!strcmp(argv[i], "--audio-lead-ms") && i + 1 < argc) {
            long lead = strtol(argv[++i], NULL, 10);
            if (lead < 0 || lead > 2000) {
                fprintf(stderr, "tvmp4mux: audio lead must be 0..2000 ms\n");
                return 2;
            }
            audio_lead_ms = (unsigned)lead;
        } else if (!strcmp(argv[i], "--matrix") && i + 1 < argc) {
            matrix709 = !strcmp(argv[++i], "709");
        } else if (!strcmp(argv[i], "--full-range")) {
            limited_range = 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (width_long <= 0 || width_long > 4096 || height_long <= 0 || height_long > 4096 ||
        fps_long <= 0 || fps_long > 240 || (width_long & 1) || (height_long & 1)) {
        fprintf(stderr, "tvmp4mux: width/height must be positive even values and fps positive\n");
        return 2;
    }
    width = (unsigned)width_long;
    height = (unsigned)height_long;
    fps = (unsigned)fps_long;
    if ((size_t)width * height > SIZE_MAX / 3U * 2U) {
        fprintf(stderr, "tvmp4mux: frame dimensions overflow\n");
        return 2;
    }
    frame_bytes = (size_t)width * height * 3U / 2U;

    snprintf(width_text, sizeof(width_text), "%u", width);
    snprintf(height_text, sizeof(height_text), "%u", height);
    snprintf(fps_text, sizeof(fps_text), "%u", fps);
    snprintf(rate_text, sizeof(rate_text), "%u", AUDIO_RATE);
    snprintf(volume_text, sizeof(volume_text), "volume=%sdB", volume_db);
    snprintf(filter_text, sizeof(filter_text), "scale=%u:%u:flags=fast_bilinear,fps=%u", width, height, fps);

    char *video_argv[32];
    int vi = 0;
    video_argv[vi++] = "ffmpeg";
    video_argv[vi++] = "-hide_banner";
    video_argv[vi++] = "-loglevel";
    video_argv[vi++] = "error";
    video_argv[vi++] = "-threads";
    video_argv[vi++] = "4";
    video_argv[vi++] = "-skip_loop_filter";
    video_argv[vi++] = "all";
    video_argv[vi++] = "-i";
    video_argv[vi++] = (char *)input;
    video_argv[vi++] = "-map";
    video_argv[vi++] = "0:v:0";
    video_argv[vi++] = "-an";
    if (scale) {
        video_argv[vi++] = "-vf";
        video_argv[vi++] = filter_text;
    }
    video_argv[vi++] = "-pix_fmt";
    video_argv[vi++] = "yuv420p";
    video_argv[vi++] = "-f";
    video_argv[vi++] = "rawvideo";
    video_argv[vi++] = "-";
    video_argv[vi] = NULL;

    char *audio_argv[32];
    int ai = 0;
    audio_argv[ai++] = "ffmpeg";
    audio_argv[ai++] = "-hide_banner";
    audio_argv[ai++] = "-loglevel";
    audio_argv[ai++] = "error";
    audio_argv[ai++] = "-i";
    audio_argv[ai++] = (char *)input;
    audio_argv[ai++] = "-map";
    audio_argv[ai++] = "0:a:0?";
    audio_argv[ai++] = "-vn";
    if (audio_duration) {
        audio_argv[ai++] = "-t";
        audio_argv[ai++] = audio_duration;
    }
    audio_argv[ai++] = "-ac";
    audio_argv[ai++] = "2";
    audio_argv[ai++] = "-ar";
    audio_argv[ai++] = rate_text;
    audio_argv[ai++] = "-af";
    audio_argv[ai++] = volume_text;
    audio_argv[ai++] = "-c:a";
    audio_argv[ai++] = "pcm_s16le";
    audio_argv[ai++] = "-f";
    audio_argv[ai++] = "s16le";
    audio_argv[ai++] = "-";
    audio_argv[ai] = NULL;

    signal(SIGPIPE, SIG_IGN);

    if (video_stdin && scale) {
        fprintf(stderr, "tvmp4mux: --video-stdin requires unscaled I420\n");
        return 2;
    }
    if (video_stdin)
        video.fd = STDIN_FILENO;
    else
        video.pid = spawn_output(video_argv, &video.fd);
    audio.pid = spawn_output(audio_argv, &audio.fd);
    if ((!video_stdin && video.pid < 0) || audio.pid < 0) {
        fprintf(stderr, "tvmp4mux: failed to start ffmpeg: %s\n", strerror(errno));
        goto done;
    }

    put_le32(video_config, width);
    put_le32(video_config + 4, height);
    put_le32(video_config + 8, fps);
    put_le32(video_config + 12, 1);
    put_le32(video_config + 16, matrix709);
    put_le32(video_config + 20, limited_range);
    put_le32(audio_config, AUDIO_RATE);
    put_le32(audio_config + 4, AUDIO_CHANNELS);
    put_le32(audio_config + 8, 16);
    put_le32(audio_config + 12, 0);
    if (emit_packet(STREAM_TYPE_VIDEO_CONFIG, 0, video_config, sizeof(video_config)) < 0 ||
        emit_packet(STREAM_TYPE_AUDIO_CONFIG, 0, audio_config, sizeof(audio_config)) < 0)
        goto done;

    {
        const unsigned prebuffer_ms = 250;
        const size_t video_cap = frame_bytes * 16U;
        const size_t audio_cap = (size_t)AUDIO_RATE * AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE;
        int started = 0;
        uint64_t start_clock = 0;

        while (!video.failed && !audio.failed) {
            uint64_t now = 0;
            int inputs_open = 0;
            int pending_output;

            if (!started) {
                uint64_t video_end = (video.units + video.length / frame_bytes) * 1000ULL / fps;
                uint64_t audio_end = (audio.units + audio.length /
                                      (AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE)) * 1000ULL / AUDIO_RATE;
                int video_ready = video.eof || video_end >= prebuffer_ms;
                int audio_ready = audio.eof || audio_end >= prebuffer_ms + audio_lead_ms;

                if (video_ready && audio_ready &&
                    (video_packet_ready(&video, frame_bytes) || video.eof) &&
                    (audio_packet_bytes(&audio) || audio.eof)) {
                    started = 1;
                    start_clock = monotonic_ms();
                }
            }
            if (started)
                now = monotonic_ms() - start_clock;

            if (started) {
                for (;;) {
                    size_t audio_bytes = audio_packet_bytes(&audio);
                    uint64_t audio_pts = audio.units * 1000ULL / AUDIO_RATE;

                    if (!audio_bytes || audio_pts > now + audio_lead_ms)
                        break;
                    if (emit_packet(STREAM_TYPE_AUDIO, audio_pts, stream_data(&audio), (uint32_t)audio_bytes) < 0)
                        goto done;
                    consume(&audio, audio_bytes);
                    audio.units += audio_bytes / (AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE);
                }
                for (;;) {
                    uint64_t video_pts = video.units * 1000ULL / fps;

                    if (!video_packet_ready(&video, frame_bytes) || video_pts > now)
                        break;
                    uint64_t before = monotonic_ms();
                    uint64_t late = before - start_clock - video_pts;
                    if (late > max_late_ms) max_late_ms = late;
                    if (emit_packet(STREAM_TYPE_VIDEO, video_pts, stream_data(&video), (uint32_t)frame_bytes) < 0)
                        goto done;
                    uint64_t elapsed = monotonic_ms() - before;
                    if (elapsed > max_write_ms) max_write_ms = elapsed;
                    if (video.units % fps == 0)
                        fprintf(stderr, "MUX_VIDEO t_ms=%llu frame=%llu late_ms=%llu write_ms=%llu queued_frames=%zu audio_bytes=%zu\n",
                                (unsigned long long)before, (unsigned long long)video.units,
                                (unsigned long long)late, (unsigned long long)elapsed,
                                video.length / frame_bytes, audio.length);
                    consume(&video, frame_bytes);
                    video.units++;
                }
            }

            /* The hardware probe can die without sending a final frame.
               Do not keep a frozen overlay up for the entire audio track. */
            if (video_stdin && video.eof && video.length < frame_bytes) {
                if (video.length || !video.units) {
                    fprintf(stderr, "tvmp4mux: incomplete video input\n");
                    goto done;
                }
                break;
            }
            pending_output = video_packet_ready(&video, frame_bytes) || audio_packet_bytes(&audio);
            if ((video.eof || video.fd < 0) && (audio.eof || audio.fd < 0) && !pending_output)
                break;

            {
                struct pollfd fds[2];
                nfds_t count = 0;
                int video_index = -1;
                int audio_index = -1;
                int ready;
                int timeout = started ? 3 : 50;

                if (video.fd >= 0) {
                    inputs_open = 1;
                    if (video.length < video_cap) {
                        video_index = (int)count;
                        fds[count].fd = video.fd;
                        fds[count].events = POLLIN;
                        fds[count].revents = 0;
                        count++;
                    }
                }
                if (audio.fd >= 0) {
                    inputs_open = 1;
                    if (audio.length < audio_cap) {
                        audio_index = (int)count;
                        fds[count].fd = audio.fd;
                        fds[count].events = POLLIN;
                        fds[count].revents = 0;
                        count++;
                    }
                }
                if (!count) {
                    if (!inputs_open && !pending_output)
                        break;
                    usleep(2000);
                    continue;
                }
                ready = poll(fds, count, timeout);
                if (ready < 0) {
                    if (errno == EINTR)
                        continue;
                    fprintf(stderr, "tvmp4mux: poll failed: %s\n", strerror(errno));
                    goto done;
                }
                if (!ready)
                    continue;
                if (video_index >= 0 && fds[video_index].revents &&
                    read_ready_stream(&video) < 0)
                    goto done;
                if (audio_index >= 0 && fds[audio_index].revents &&
                    read_ready_stream(&audio) < 0)
                    goto done;
            }
        }
    }

    if (emit_packet(STREAM_TYPE_EOS, 0, NULL, 0) < 0)
        goto done;
    result = 0;

done:
    fprintf(stderr, "MUX_STATS frames=%llu audio_samples=%llu max_late_ms=%llu max_write_ms=%llu remaining_video_bytes=%zu status=%d\n",
            (unsigned long long)video.units, (unsigned long long)audio.units,
            (unsigned long long)max_late_ms, (unsigned long long)max_write_ms, video.length, result);
    terminate_stream(&video);
    terminate_stream(&audio);
    free_stream(&video);
    free_stream(&audio);
    return result;
}
