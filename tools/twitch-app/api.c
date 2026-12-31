#define _GNU_SOURCE
#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>

/* ------------------------------------------------------------------ */
/* Token persistence                                                   */
/* ------------------------------------------------------------------ */

static void token_dir(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "%s", TWITCH_TOKEN_PATH);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir(dir, 0700); }
}

bool twitch_token_load(char *out, size_t cap) {
    FILE *f = fopen(TWITCH_TOKEN_PATH, "r");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    while (n && (out[n-1] == '\n' || out[n-1] == '\r' || out[n-1] == ' ')) out[--n] = 0;
    out[n] = 0;
    return n > 0;
}

bool twitch_token_save(const char *token) {
    if (!token || !*token) return false;
    token_dir();
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", TWITCH_TOKEN_PATH);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    fputs(token, f);
    fputc('\n', f);
    if (fclose(f)) { unlink(tmp); return false; }
    chmod(tmp, 0600);
    return rename(tmp, TWITCH_TOKEN_PATH) == 0;
}

void twitch_token_clear(void) {
    unlink(TWITCH_TOKEN_PATH);
}

/* ------------------------------------------------------------------ */
/* Catalog                                                             */
/* ------------------------------------------------------------------ */

/* Placeholder entries so the browse screen is navigable before the real
 * Twitch directory API exists. The first entry is a pseudo-channel that
 * resolves to a local file, letting the whole video path be exercised
 * without network access. */
int twitch_catalog(TwitchStream *list, int max) {
    static const struct { const char *ch, *title, *game; int viewers; } seed[] = {
        { "local:test",  "Local test file (pipeline check)", "",        0 },
        { "local:bouncy","Bouncy ball 1080p60 (pip asset)",  "",        0 },
        { "riotgames",   "Unresolved - needs Twitch API",   "",       -1 },
        { "shroud",      "Unresolved - needs Twitch API",   "",       -1 },
        { "xqc",         "Unresolved - needs Twitch API",   "",       -1 },
        { "asmongold",   "Unresolved - needs Twitch API",   "",       -1 },
    };
    int n = 0;
    for (size_t i = 0; i < sizeof seed / sizeof seed[0] && n < max; i++) {
        TwitchStream *s = &list[n++];
        memset(s, 0, sizeof *s);
        snprintf(s->channel, sizeof s->channel, "%s", seed[i].ch);
        snprintf(s->title,   sizeof s->title,   "%s", seed[i].title);
        snprintf(s->game,    sizeof s->game,    "%s", seed[i].game);
        s->viewers = seed[i].viewers;
        s->live = true;
        s->quality = 0;
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* Resolve                                                             */
/* ------------------------------------------------------------------ */

/* "local:<name>" pseudo-channels map to files under /home/chiq/pip so the
 * skeleton can be exercised end-to-end without network/TLS. Real Twitch
 * resolution (OAuth token -> GQL/usher -> HLS URL) is TODO. */
bool twitch_resolve(const char *channel, int quality, char *url, size_t cap) {
    (void)quality;
    if (!channel || strncmp(channel, "local:", 6)) return false;
    const char *name = channel + 6;
    static const struct { const char *name, *path; } files[] = {
        { "test",   "/home/chiq/pip/bp-hylt-1080p60-aac.mp4" },
        { "bouncy", "/home/chiq/pip/bp-hylt-1080p60-aac.mp4" },
    };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (!strcmp(name, files[i].name)) {
            struct stat st;
            if (stat(files[i].path, &st)) return false;
            snprintf(url, cap, "%s", files[i].path);
            return true;
        }
    }
    return false;
}
