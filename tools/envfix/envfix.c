/*
 * envfix - enforce required vars in the MStar U-Boot env blocks on eMMC.
 *
 * Env layout (verified against dumps): FOUR copies total, all inside the
 * MPOOL eMMC partition (p2 @ 0x500000):
 *   live pair   @ 0x674000 / 0x684000  (MPOOL 0x174000/0x184000)
 *   rescue pair @ 0x6E0000 / 0x6F0000  (MPOOL 0x1e0000/0x1f0000,
 *                BrickTerminator RestoreEnv source)
 * Each copy = crc32(4B LE) + data(0xFFFC), stride 0x10000.
 * Data = "name=value\0" entries, zero padded. CRC = zlib crc32 over the
 * full 0xFFFC data area.
 *
 * Required vars:
 *   partial_partition=ON - MBOOT needs it to mount panel/cusdata at cold
 *     boot; OFF -> "Panle is not ready" warmboot loop. MBOOT can flip it
 *     (DisablePartialAuthentication / BrickTerminator env restore).
 *   db_table=1 - forces read_dbtable() instead of write_dbtable(), which
 *     rewrites the panel record into MPOOL (corruption vector, see
 *     Nov-13 incident). If the var is absent, dbtable_init defaults to
 *     WRITE - so it must exist AND equal 1.
 *
 * Safety:
 *  - verifies stored CRC of every copy before touching anything
 *  - round-trip check: re-serializing parsed vars must reproduce the
 *    original data byte-for-byte, else aborts without writing
 *  - self-check: rebuilt data must contain every required var
 *  - dumps original bytes of dirty regions to BACKUP_PATH before writing
 *
 * Usage: envfix [--check] [device]
 * device defaults to /home/chiq/mmcblk0, /tmp/devx/mmcblk0, /dev/mmcblk0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include "../uartlog/uartlog.h"

#define ENV_OFF      0x674000UL   /* live env pair */
#define RESCUE_OFF   0x6E0000UL   /* BrickTerminator rescue pair */
#define NREGIONS     2
static const uint32_t region_off[NREGIONS] = { ENV_OFF, RESCUE_OFF };
#define COPY_SIZE    0x10000UL
#define DATA_SIZE    0xFFFCUL
#define NCOPIES      2
#define MAXVARS      512
#define BACKUP_PATH  "/home/chiq/envfix_backup.bin"

static const char *REQ_NAME[] = { "partial_partition", "db_table" };
static const char *REQ_VAL[]  = { "ON",              "1" };
#define NREQ (sizeof REQ_NAME / sizeof REQ_NAME[0])

static uint32_t crc_table[256];
static int crc_ready;

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : (c >> 1);
        crc_table[i] = c;
    }
    crc_ready = 1;
}

static uint32_t crc32_z(uint32_t crc, const unsigned char *buf, size_t len)
{
    if (!crc_ready) crc_init();
    crc ^= 0xFFFFFFFFUL;
    for (size_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFUL;
}

struct var { uint32_t off, len; };

/* parse "name=value\0" entries; returns count, fills vars[] with offsets */
static int parse_vars(const unsigned char *data, struct var *vars)
{
    int n = 0;
    uint32_t pos = 0;
    while (pos < DATA_SIZE && data[pos] != 0) {
        uint32_t e = pos;
        while (e < DATA_SIZE && data[e] != '=' && data[e] != 0) e++;
        if (e >= DATA_SIZE || data[e] != '=') break;   /* malformed: stop */
        uint32_t s = e + 1;
        while (s < DATA_SIZE && data[s] != 0) s++;
        if (n < MAXVARS) { vars[n].off = pos; vars[n].len = s - pos; n++; }
        pos = s + 1;
    }
    return n;
}

/* index of var named `name`, or -1. *voff/*vlen = value offset/len in data */
static int find_var(const unsigned char *data, const struct var *vars, int n,
                    const char *name, uint32_t *voff, uint32_t *vlen)
{
    size_t nl = strlen(name);
    for (int i = 0; i < n; i++) {
        const unsigned char *v = data + vars[i].off;
        if (vars[i].len > nl + 1 && memcmp(v, name, nl) == 0 && v[nl] == '=') {
            *voff = vars[i].off + nl + 1;
            *vlen = vars[i].len - nl - 1;
            return i;
        }
    }
    return -1;
}

static int value_is(const unsigned char *data, uint32_t voff, uint32_t vlen,
                    const char *val)
{
    size_t vl = strlen(val);
    return vlen == vl && memcmp(data + voff, val, vl) == 0;
}

/* which required-var index does vars[i] correspond to, or -1 */
static int req_index_of(const unsigned char *data, const struct var *vars, int i)
{
    const unsigned char *v = data + vars[i].off;
    for (int r = 0; r < (int)NREQ; r++) {
        size_t nl = strlen(REQ_NAME[r]);
        if (vars[i].len > nl + 1 && memcmp(v, REQ_NAME[r], nl) == 0 && v[nl] == '=')
            return r;
    }
    return -1;
}

int main(int argc, char **argv)
{
    int check_only = 0;
    const char *devpath = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--check")) check_only = 1;
        else if (argv[i][0] != '-') devpath = argv[i];
        else { fprintf(stderr, "usage: envfix [--check] [device]\n"); return 2; }
    }

    static const char *candidates[] = {
        "/home/chiq/mmcblk0", "/tmp/devx/mmcblk0", "/dev/mmcblk0", NULL
    };
    int fd = -1;
    const char *used = NULL;
    if (devpath) {
        fd = open(devpath, check_only ? O_RDONLY : O_RDWR);
        used = devpath;
    } else {
        for (int i = 0; candidates[i]; i++) {
            fd = open(candidates[i], check_only ? O_RDONLY : O_RDWR);
            if (fd >= 0) { used = candidates[i]; break; }
        }
    }
    ulog_init();
    if (fd < 0) {
        fprintf(stderr, "envfix: cannot open device: %s\n", strerror(errno));
        ulog("envfix", "cannot open device: %s", strerror(errno));
        return 1;
    }

    /* imgs[r] = NCOPIES*COPY_SIZE bytes read at region_off[r] */
    static unsigned char imgs[NREGIONS][NCOPIES * COPY_SIZE];
    int need_fix[NREGIONS] = {0}, bad_crc[NREGIONS] = {0};
    int any_need = 0, any_bad = 0;

    for (int r = 0; r < NREGIONS; r++) {
        uint32_t off = region_off[r];
        if (pread(fd, imgs[r], sizeof imgs[r], off) != (ssize_t)sizeof imgs[r]) {
            fprintf(stderr, "envfix: read failed at 0x%x: %s\n",
                    off, strerror(errno));
            close(fd); return 1;
        }
        for (int c = 0; c < NCOPIES; c++) {
            unsigned char *copy = imgs[r] + c * COPY_SIZE;
            uint32_t stored = (uint32_t)copy[0] | ((uint32_t)copy[1] << 8) |
                              ((uint32_t)copy[2] << 16) | ((uint32_t)copy[3] << 24);
            uint32_t calc = crc32_z(0, copy + 4, DATA_SIZE);
            const char *tag = "";
            if (calc != stored) {
                bad_crc[r] = 1;
                printf("region 0x%x copy%d: BAD CRC stored=%08x calc=%08x\n",
                       off, c, stored, calc);
            } else {
                printf("region 0x%x copy%d: CRC ok\n", off, c);
            }
            struct var vars[MAXVARS];
            int n = parse_vars(copy + 4, vars);
            for (int q = 0; q < (int)NREQ; q++) {
                uint32_t voff = 0, vlen = 0;
                int vi = find_var(copy + 4, vars, n, REQ_NAME[q], &voff, &vlen);
                if (vi < 0) {
                    printf("region 0x%x copy%d: %s MISSING (%d vars)%s\n",
                           off, c, REQ_NAME[q], n, tag);
                    need_fix[r] = 1;
                } else if (!value_is(copy + 4, voff, vlen, REQ_VAL[q])) {
                    printf("region 0x%x copy%d: %s=%.*s (want %s)%s\n",
                           off, c, REQ_NAME[q], (int)vlen, copy + 4 + voff,
                           REQ_VAL[q], tag);
                    need_fix[r] = 1;
                } else {
                    printf("region 0x%x copy%d: %s=%s ok\n",
                           off, c, REQ_NAME[q], REQ_VAL[q]);
                }
            }
        }
        any_need |= need_fix[r];
        any_bad |= bad_crc[r];
    }

    if (check_only) { close(fd); return any_bad ? 1 : (any_need ? 3 : 0); }
    if (!any_need) { printf("envfix: all required vars OK, nothing to do\n"); close(fd); return 0; }
    if (any_bad) {
        fprintf(stderr, "envfix: refusing to write - CRC mismatch (unknown format?)\n");
        ulog("envfix", "BAD CRC - refusing to write");
        close(fd); return 1;
    }

    /* patch each dirty region: enforce required vars in both copies.
       Round-trip check: serialization of parsed vars must equal original. */
    static unsigned char newimgs[NREGIONS][NCOPIES * COPY_SIZE];
    for (int r = 0; r < NREGIONS; r++) {
        if (!need_fix[r]) continue;
        memcpy(newimgs[r], imgs[r], sizeof newimgs[r]);
        for (int c = 0; c < NCOPIES; c++) {
            unsigned char *copy = newimgs[r] + c * COPY_SIZE;
            unsigned char *data = copy + 4;
            struct var vars[MAXVARS];
            int n = parse_vars(data, vars);
            /* round-trip verify */
            unsigned char rebuilt[DATA_SIZE];
            memset(rebuilt, 0, sizeof rebuilt);
            uint32_t rp = 0;
            int bad = 0;
            for (int i = 0; i < n; i++) {
                if (rp + vars[i].len + 1 > DATA_SIZE) { bad = 1; break; }
                memcpy(rebuilt + rp, data + vars[i].off, vars[i].len);
                rp += vars[i].len;
                rebuilt[rp++] = 0;
            }
            if (bad || memcmp(rebuilt, data, DATA_SIZE) != 0) {
                fprintf(stderr, "envfix: region 0x%x copy%d round-trip mismatch - aborting\n",
                        region_off[r], c);
                ulog("envfix", "ABORT round-trip mismatch region 0x%x copy%d",
                     region_off[r], c);
                close(fd); return 1;
            }
            /* rebuild data area enforcing required vars, preserving order;
               append required vars that were missing */
            int seen[NREQ] = {0};
            unsigned char out[DATA_SIZE];
            memset(out, 0, sizeof out);
            uint32_t op = 0;
            for (int i = 0; i < n; i++) {
                const unsigned char *v = data + vars[i].off;
                int ri = req_index_of(data, vars, i);
                if (ri >= 0) {
                    size_t nl = strlen(REQ_NAME[ri]), vl = strlen(REQ_VAL[ri]);
                    if (op + nl + 1 + vl + 1 > DATA_SIZE) { bad = 1; break; }
                    memcpy(out + op, REQ_NAME[ri], nl);
                    out[op + nl] = '=';
                    memcpy(out + op + nl + 1, REQ_VAL[ri], vl);
                    op += nl + 1 + vl;
                    out[op++] = 0;
                    seen[ri] = 1;
                } else {
                    if (op + vars[i].len + 1 > DATA_SIZE) { bad = 1; break; }
                    memcpy(out + op, v, vars[i].len);
                    op += vars[i].len;
                    out[op++] = 0;
                }
            }
            if (bad) {
                fprintf(stderr, "envfix: region 0x%x copy%d overflow - aborting\n",
                        region_off[r], c);
                close(fd); return 1;
            }
            for (int q = 0; q < (int)NREQ; q++) {
                if (seen[q]) continue;
                size_t nl = strlen(REQ_NAME[q]), vl = strlen(REQ_VAL[q]);
                if (op + nl + 1 + vl + 1 > DATA_SIZE) {
                    fprintf(stderr, "envfix: region 0x%x copy%d no room for %s\n",
                            region_off[r], c, REQ_NAME[q]);
                    close(fd); return 1;
                }
                memcpy(out + op, REQ_NAME[q], nl);
                out[op + nl] = '=';
                memcpy(out + op + nl + 1, REQ_VAL[q], vl);
                op += nl + 1 + vl;
                out[op++] = 0;
            }
            /* self-check: every required var present with required value */
            struct var nv[MAXVARS];
            int nn = parse_vars(out, nv);
            int selfok = 1;
            for (int q = 0; q < (int)NREQ && selfok; q++) {
                uint32_t nvo = 0, nvl = 0;
                int vi = find_var(out, nv, nn, REQ_NAME[q], &nvo, &nvl);
                if (vi < 0 || !value_is(out, nvo, nvl, REQ_VAL[q])) selfok = 0;
            }
            if (!selfok) {
                fprintf(stderr, "envfix: region 0x%x copy%d self-check failed - aborting\n",
                        region_off[r], c);
                close(fd); return 1;
            }
            memcpy(data, out, DATA_SIZE);
            uint32_t crc = crc32_z(0, data, DATA_SIZE);
            copy[0] = crc & 0xFF;
            copy[1] = (crc >> 8) & 0xFF;
            copy[2] = (crc >> 16) & 0xFF;
            copy[3] = (crc >> 24) & 0xFF;
            printf("region 0x%x copy%d: patched, new crc=%08x\n",
                   region_off[r], c, crc);
        }
    }

    /* backup originals of dirty regions before write */
    int bfd = open(BACKUP_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (bfd >= 0) {
        for (int r = 0; r < NREGIONS; r++) {
            if (!need_fix[r]) continue;
            if (write(bfd, imgs[r], sizeof imgs[r]) != (ssize_t)sizeof imgs[r])
                fprintf(stderr, "envfix: backup write incomplete (region %d)\n", r);
        }
        close(bfd);
        printf("envfix: backup -> %s\n", BACKUP_PATH);
    } else {
        fprintf(stderr, "envfix: cannot write backup %s: %s (continuing)\n",
                BACKUP_PATH, strerror(errno));
    }

    for (int r = 0; r < NREGIONS; r++) {
        if (!need_fix[r]) continue;
        if (pwrite(fd, newimgs[r], sizeof newimgs[r], region_off[r]) !=
            (ssize_t)sizeof newimgs[r]) {
            fprintf(stderr, "envfix: write failed at 0x%x: %s\n",
                    region_off[r], strerror(errno));
            ulog("envfix", "WRITE FAILED region 0x%x: %s",
                 region_off[r], strerror(errno));
            close(fd); return 1;
        }
        printf("envfix: wrote %d copies at 0x%x on %s\n",
               NCOPIES, region_off[r], used);
        ulog("envfix", "FIXED region 0x%x (%d copies) on %s",
             region_off[r], NCOPIES, used);
    }
    close(fd);
    return 0;
}
