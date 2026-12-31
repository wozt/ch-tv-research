#define _GNU_SOURCE
#include "player.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Port of tools/pip/fhd-play.sh to C. Pipeline topology is identical:
 *   ffremux -i SRC -c:v copy -bsf:v h264_mp4toannexb -f h264 -> VFIFO
 *   ffmpeg  -i SRC -map 0:a:0 -ac 2 -ar 48000 -f s16le      -> AFIFO
 *   pcmplay /dev/snd/pcmC0D1p 48000 2 <AFIFO  (gated on OMX_FIRST)
 *   omx-fhd 2 VFIFO 2 CW CH 0 0 VH FPS FPS, stderr -> SFIFO
 *   stats consumer reads SFIFO, releases the audio gate on OMX_FIRST.
 * Video reaches the screen through the GE overlay plane, not the GL
 * canvas, so it stays at full rate regardless of UI cost. */

#define PIPDIR "/home/chiq/pip"
#define MAX_LINE 512

static pid_t decoder_pid, audio_pid, vprod_pid, aprod_pid;
static pthread_t stats_thread;
static int stats_thread_started;
static volatile sig_atomic_t stats_stop;
static int gate_fd = -1;                 /* parent end of GFIFO, O_RDWR */
static char vfifo[64], afifo[64], gfifo[64], sfifo[64];
static char last_error[256] = "not started";
static PlayerState state = PLAYER_IDLE;

static void set_error(const char *msg) {
    snprintf(last_error, sizeof last_error, "%s", msg);
    if (state == PLAYER_RUNNING || state == PLAYER_IDLE) state = PLAYER_FAILED;
}

static int spawn_at(const char *path, char *const argv[], char **envp) {
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    pid_t pid = 0;
    int rc = posix_spawnp(&pid, path, &fa, NULL, argv, envp);
    posix_spawn_file_actions_destroy(&fa);
    return rc ? -1 : (int)pid;
}

/* Probe: ffremux -hide_banner -i SRC, parse the "Stream .*Video:" line
 * for WxH / fps / codec=h264, mirroring the grep+awk logic in the script. */
static bool probe_source(const char *src, int *vw, int *vh, int *fps,
                         bool *has_audio) {
    int pfd[2];
    if (pipe(pfd)) return false;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(pfd[1], 1); dup2(pfd[1], 2);
        close(pfd[0]); close(pfd[1]);
        char *av[] = { "ffremux", "-nostdin", "-hide_banner", "-i",
                       (char *)src, NULL };
        execv(PIPDIR "/ffremux", av);
        _exit(127);
    }
    close(pfd[1]);
    FILE *f = fdopen(pfd[0], "r");
    if (!f) { close(pfd[0]); kill(pid, SIGKILL); waitpid(pid, NULL, 0); return false; }
    char line[MAX_LINE];
    bool audio = false;
    int w = 0, h = 0;
    double rate = 0;
    while (fgets(line, sizeof line, f)) {
        if (strstr(line, "Stream") && strstr(line, "Video:")) {
            char *p = strstr(line, "Video:");
            if (p && strstr(p, "h264")) {
                for (char *q = p; *q && !w; q++) {
                    if (isdigit((unsigned char)*q)) {
                        int a = atoi(q);
                        char *e = strchr(q, 'x');
                        if (e && isdigit((unsigned char)e[1])) { w = a; h = atoi(e + 1); }
                        break;
                    }
                }
                char *fpsp = strstr(line, "fps");
                if (fpsp) {
                    char *s = fpsp;
                    while (s > line && (isdigit((unsigned char)s[-1]) || s[-1] == '.')) s--;
                    rate = strtod(s, NULL);
                }
            }
        } else if (strstr(line, "Stream") && strstr(line, "Audio:")) {
            audio = true;
        }
    }
    fclose(f);
    int st;
    waitpid(pid, &st, 0);
    if (w <= 0 || h <= 0) return false;
    int r = rate > 0 ? (int)(rate + 0.5) : 30;
    if (r <= 0 || r > 240) r = 30;
    *vw = w; *vh = h; *fps = r; *has_audio = audio;
    return true;
}

/* Stats consumer: reads omx-fhd stderr lines from SFIFO, releases the
 * audio gate on OMX_FIRST (like the shell coproc), exits at EOF or when
 * stats_stop is set. The fifo is opened O_NONBLOCK and drained with
 * poll(): a blocking fopen() here would hang forever when omx-fhd dies
 * before ever opening its stderr end, and the later pthread_join()
 * would freeze the whole UI. */
static void *stats_consumer(void *arg) {
    (void)arg;
    int fd = open(sfifo, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return NULL;
    char buf[1024];
    size_t used = 0;
    bool first = false;
    for (;;) {
        if (stats_stop) break;
        struct pollfd pfd = { fd, POLLIN, 0 };
        int pr = poll(&pfd, 1, 100);
        if (pr < 0) { if (errno == EINTR) continue; break; }
        if (pr == 0) continue;
        ssize_t n = read(fd, buf + used, sizeof buf - used);
        if (n < 0) { if (errno == EAGAIN || errno == EINTR) continue; break; }
        if (n == 0) break;               /* all writers gone: EOF */
        used += (size_t)n;
        /* Consume complete lines; keep a partial tail for next read. */
        char *start = buf;
        for (char *nl; (nl = memchr(start, '\n', used - (size_t)(start - buf))); ) {
            *nl = 0;
            if (!first && !strncmp(start, "OMX_FIRST", 9)) {
                first = true;
                if (gate_fd >= 0) { char b = 'x'; (void)!write(gate_fd, &b, 1); }
            }
            /* GE flipspan / OMX_STATS / iniparser noise are consumed
               silently. */
            start = nl + 1;
        }
        used -= (size_t)(start - buf);
        memmove(buf, start, used);
        if (used >= sizeof buf - 1) used = 0;   /* pathological: drop */
    }
    close(fd);
    return NULL;
}

static void make_fifos(void) {
    snprintf(vfifo, sizeof vfifo, "%s/tw-v-%d.fifo", PIPDIR, (int)getpid());
    snprintf(afifo, sizeof afifo, "%s/tw-a-%d.fifo", PIPDIR, (int)getpid());
    snprintf(gfifo, sizeof gfifo, "%s/tw-g-%d.fifo", PIPDIR, (int)getpid());
    snprintf(sfifo, sizeof sfifo, "/tmp/tw-s-%d.fifo", (int)getpid());
    unlink(vfifo); unlink(afifo); unlink(gfifo); unlink(sfifo);
    mkfifo(vfifo, 0600); mkfifo(afifo, 0600);
    mkfifo(gfifo, 0600); mkfifo(sfifo, 0600);
}

static void rm_fifos(void) {
    unlink(vfifo); unlink(afifo); unlink(gfifo); unlink(sfifo);
}

/* ffmpeg/ffremux env: uClibc runtime paths only (no OMX preload needed). */
static void ff_env(char **envp) {
    static char l1[256];
    snprintf(l1, sizeof l1,
        "LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:"
        "/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:"
        "/applications/Vudu/lib:/mslib/TLS");
    envp[0] = l1;
    envp[1] = "PATH=" PIPDIR ":/usr/bin:/bin:/sbin:/usr/sbin";
    envp[2] = NULL;
}

/* pcmplay env: ff env + PCM_GATE/PCM_START_DELAY_US. */
static void pcm_env(char **envp, const char *gate) {
    static char l2[300];
    ff_env(envp);                    /* envp[0..2], envp[2]=NULL */
    snprintf(l2, sizeof l2, "PCM_GATE=%s", gate);
    envp[2] = l2;
    envp[3] = "PCM_START_DELAY_US=0";
    envp[4] = NULL;
}

/* omx-fhd env: LD paths + OMX preload + GE_* geometry (fhd-play.sh). */
static void omx_env(char **envp, const char *ge_box,
                    int srcw, int srch, int alpha) {
    static char l1[256], l2[256], l3[96], l4[64], l5[64], l6[64];
    snprintf(l1, sizeof l1,
        "LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:"
        "/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:"
        "/applications/Vudu/lib:/mslib/TLS");
    snprintf(l2, sizeof l2,
        "LD_PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:"
        "/mslib/utopia/libapiPNL.so:" PIPDIR "/omxshim.so");
    snprintf(l3, sizeof l3, "GE_BOX=%s", ge_box);
    snprintf(l4, sizeof l4, "GE_SRCW=%d", srcw);
    snprintf(l5, sizeof l5, "GE_SRCH=%d", srch);
    snprintf(l6, sizeof l6, "GEPIX_A=%d", alpha);
    envp[0] = l1; envp[1] = l2; envp[2] = l3; envp[3] = l4;
    envp[4] = l5; envp[5] = l6;
    envp[6] = "GE_RT=1"; envp[7] = "OMX_QUIET=1";
    envp[8] = "PATH=" PIPDIR ":/usr/bin:/bin:/sbin:/usr/sbin";
    envp[9] = NULL;
}

bool player_start(const char *src, int x, int y, int w, int h, int alpha) {
    player_stop();
    state = PLAYER_IDLE;
    last_error[0] = 0;

    struct stat st;
    if (!src || stat(src, &st)) { set_error("source not found"); return false; }

    int vw = 0, vh = 0, fps = 0;
    bool audio = false;
    if (!probe_source(src, &vw, &vh, &fps, &audio)) {
        set_error("probe failed (h264 only)");
        return false;
    }

    /* Coded geometry: macroblock-aligned, like fhd-play.sh. */
    int cw = (vw + 15) / 16 * 16;
    int ch = (vh + 15) / 16 * 16;

    /* Clamp box into the 1920x1080 overlay surface, even dims. */
    if (w > 1920) w = 1920;
    if (h > 1080) h = 1080;
    if (x + w > 1920) w = 1920 - x;
    if (y + h > 1080) h = 1080 - y;
    w = w / 2 * 2; h = h / 2 * 2;
    if (w < 2 || h < 2) { set_error("box too small"); return false; }
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;

    make_fifos();

    /* Gate fifo held O_RDWR by the parent, like `exec 3<>GFIFO`. */
    gate_fd = open(gfifo, O_RDWR | O_NONBLOCK);
    if (gate_fd < 0) { set_error("gate fifo open failed"); rm_fifos(); return false; }

    char *fenv[8]; ff_env(fenv);
    char srcbuf[1024];
    snprintf(srcbuf, sizeof srcbuf, "%s", src);

    /* Video producer. */
    {
        char *av[] = { "ffremux", "-nostdin", "-y", "-v", "error",
                       "-i", srcbuf, "-map", "0:v:0", "-c:v", "copy",
                       "-bsf:v", "h264_mp4toannexb", "-f", "h264",
                       vfifo, NULL };
        vprod_pid = spawn_at(PIPDIR "/ffremux", av, fenv);
        if (vprod_pid < 0) { set_error("ffremux spawn failed"); goto fail; }
    }

    /* Audio producer + gated ALSA player (optional). */
    if (audio) {
        char *av[] = { "ffmpeg", "-nostdin", "-y", "-v", "error",
                       "-i", srcbuf, "-map", "0:a:0", "-ac", "2",
                       "-ar", "48000", "-f", "s16le", afifo, NULL };
        aprod_pid = spawn_at(PIPDIR "/ffmpeg", av, fenv);
        if (aprod_pid < 0) aprod_pid = 0;   /* continue muted */

        /* pcmplay needs stdin <- AFIFO: use sh -c like the script's
         * subshell `( export PCM_GATE=...; exec ./pcmplay ... <AFIFO )`. */
        char *penv[16]; pcm_env(penv, gfifo);
        char cmd[1200];
        snprintf(cmd, sizeof cmd,
            "cd %s && exec ./pcmplay /dev/snd/pcmC0D1p 48000 2>/dev/null <%s",
            PIPDIR, afifo);
        char *sh_argv[] = { "sh", "-c", cmd, NULL };
        audio_pid = spawn_at("/bin/sh", sh_argv, penv);
        if (audio_pid < 0) audio_pid = 0;
    }

    /* OMX decoder; stderr -> SFIFO via dup2 file action. */
    {
        char box[64];
        snprintf(box, sizeof box, "%d,%d,%d,%d", x, y, w, h);
        char cws[16], chs[16], vhs[16], fpss[16], fps2[16];
        snprintf(cws, sizeof cws, "%d", cw);
        snprintf(chs, sizeof chs, "%d", ch);
        snprintf(vhs, sizeof vhs, "%d", vh);
        snprintf(fpss, sizeof fpss, "%d", fps);
        snprintf(fps2, sizeof fps2, "%d", fps);
        char *av[] = { "omx-fhd", "2", vfifo, "2", cws, chs, "0", "0",
                       vhs, fpss, fps2, NULL };
        char *oenv[16]; omx_env(oenv, box, vw, vh, alpha);

        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        int sfd = open(sfifo, O_WRONLY | O_NONBLOCK);
        if (sfd < 0) {
            posix_spawn_file_actions_destroy(&fa);
            set_error("sfifo open failed");
            goto fail;
        }
        posix_spawn_file_actions_adddup2(&fa, sfd, 2);
        posix_spawn_file_actions_addclose(&fa, sfd);
        int rc = posix_spawnp(&decoder_pid, PIPDIR "/omx-fhd", &fa, NULL, av, oenv);
        posix_spawn_file_actions_destroy(&fa);
        close(sfd);
        if (rc) { set_error("omx-fhd spawn failed"); goto fail; }
    }

    /* Stats consumer thread opens SFIFO for reading; it unblocks once
     * the decoder's stderr fd is inherited (already dup'd above). */
    stats_stop = 0;
    stats_thread_started = !pthread_create(&stats_thread, NULL,
                                           stats_consumer, NULL);

    state = PLAYER_RUNNING;
    return true;

fail:
    player_stop();
    return false;
}

PlayerState player_poll(void) {
    if (state != PLAYER_RUNNING) return state;
    int st;
    pid_t r = waitpid(decoder_pid, &st, WNOHANG);
    if (r == decoder_pid) {
        decoder_pid = 0;
        PlayerState end = WIFEXITED(st) && WEXITSTATUS(st) == 0
            ? PLAYER_ENDED : PLAYER_FAILED;
        player_stop();
        state = end;
        return state;
    }
    return state;
}

/* Reap one tracked pid if it already exited; returns true when dead. */
static bool reap_pid(pid_t *slot) {
    if (*slot <= 0) return true;
    int st;
    pid_t r = waitpid(*slot, &st, WNOHANG);
    if (r == *slot || (r < 0 && errno == ECHILD)) { *slot = 0; return true; }
    return false;
}

void player_stop(void) {
    pid_t *slots[] = { &decoder_pid, &audio_pid, &vprod_pid, &aprod_pid };
    bool any = false;
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++)
        if (*slots[i] > 0) { kill(*slots[i], SIGTERM); any = true; }
    if (any) {
        /* OMX teardown needs grace (fhd-play.sh: kill -9 wedges VDEC
         * kernel threads). Poll instead of a fixed sleep so the common
         * case returns as soon as the children are really gone. */
        for (int waited = 0; waited < 4000; waited += 50) {
            bool alive = false;
            for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++)
                if (!reap_pid(slots[i])) alive = true;
            if (!alive) break;
            usleep(50000);
        }
        for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++)
            if (*slots[i] > 0) { kill(*slots[i], SIGKILL); reap_pid(slots[i]); }
    }
    decoder_pid = audio_pid = vprod_pid = aprod_pid = 0;
    if (stats_thread_started) {
        stats_stop = 1;
        pthread_join(stats_thread, NULL);
        stats_thread_started = 0;
    }

    /* Always clear+hide the GE layer or the TV shows a frozen frame. */
    pid_t l = fork();
    if (l == 0) {
        char *av[] = { "lhide", NULL };
        execv(PIPDIR "/lhide", av);
        _exit(0);
    } else if (l > 0) { int st; waitpid(l, &st, 0); }

    if (gate_fd >= 0) { close(gate_fd); gate_fd = -1; }
    rm_fifos();
    if (state == PLAYER_RUNNING) state = PLAYER_IDLE;
}

bool player_running(void) { return state == PLAYER_RUNNING; }
const char *player_last_error(void) { return last_error; }
