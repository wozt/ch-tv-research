/* Minimal WebSocket client for the TV's WebUIService (127.0.0.1:3697).
 * Usage: tvws '<json command>' ['<json command>' ...]
 * Each command is a full JSON object like {"sn":1,"name":"GetUIConfig","args":null}
 * A trailing space is appended automatically (server expects it).
 * Prints every received text frame.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int ws_send(int fd, const char *payload, size_t len) {
    unsigned char hdr[14];
    size_t pos = 0;
    hdr[pos++] = 0x81; /* FIN + text */
    if (len < 126) {
        hdr[pos++] = 0x80 | (unsigned char)len;
    } else if (len < 65536) {
        hdr[pos++] = 0x80 | 126;
        hdr[pos++] = (len >> 8) & 0xff;
        hdr[pos++] = len & 0xff;
    } else {
        hdr[pos++] = 0x80 | 127;
        for (int i = 7; i >= 0; i--) hdr[pos++] = (len >> (8 * i)) & 0xff;
    }
    unsigned char mask[4];
    srand((unsigned)time(NULL) ^ (unsigned)getpid());
    for (int i = 0; i < 4; i++) mask[i] = rand() & 0xff;
    memcpy(hdr + pos, mask, 4); pos += 4;
    if (send(fd, hdr, pos, 0) < 0) return -1;
    /* send payload masked in chunks */
    unsigned char *buf = malloc(len);
    if (!buf) return -1;
    for (size_t i = 0; i < len; i++) buf[i] = payload[i] ^ mask[i % 4];
    ssize_t r = send(fd, buf, len, 0);
    free(buf);
    return r == (ssize_t)len ? 0 : -1;
}

/* read one WS frame; returns payload in *out (malloc'd), len in *outlen; 0 ok, -1 closed, -2 timeout */
static int ws_recv(int fd, char **out, size_t *outlen, int timeout_ms) {
    fd_set rf; struct timeval tv;
    FD_ZERO(&rf); FD_SET(fd, &rf);
    tv.tv_sec = timeout_ms / 1000; tv.tv_usec = (timeout_ms % 1000) * 1000;
    int sel = select(fd + 1, &rf, NULL, NULL, &tv);
    if (sel <= 0) return -2;

    unsigned char h[2];
    ssize_t r = recv(fd, h, 2, MSG_WAITALL);
    if (r < 2) return -1;
    int opcode = h[0] & 0x0f;
    int masked = h[1] & 0x80;
    uint64_t len = h[1] & 0x7f;
    if (len == 126) {
        unsigned char b[2];
        if (recv(fd, b, 2, MSG_WAITALL) < 2) return -1;
        len = ((uint64_t)b[0] << 8) | b[1];
    } else if (len == 127) {
        unsigned char b[8];
        if (recv(fd, b, 8, MSG_WAITALL) < 8) return -1;
        len = 0;
        for (int i = 0; i < 8; i++) len = (len << 8) | b[i];
    }
    unsigned char mask[4] = {0};
    if (masked && recv(fd, mask, 4, MSG_WAITALL) < 4) return -1;
    if (len > 16 * 1024 * 1024) return -1;
    char *buf = malloc(len + 1);
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) { free(buf); return -1; }
        got += n;
    }
    if (masked) for (size_t i = 0; i < len; i++) buf[i] ^= mask[i % 4];
    buf[len] = 0;
    if (opcode == 0x8) { free(buf); return -1; } /* close */
    if (opcode == 0x9) { /* ping -> pong */
        unsigned char p[2] = {0x8a, 0x80};
        send(fd, p, 2, 0);
        free(buf);
        return ws_recv(fd, out, outlen, timeout_ms);
    }
    *out = buf; *outlen = len;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s '<json>' ['<json>' ...]\n", argv[0]);
        return 2;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {0};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(3697);
    inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        perror("connect"); return 1;
    }
    const char *req =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1:3697\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Protocol: mstar-webui-c2s\r\n"
        "\r\n";
    if (send(fd, req, strlen(req), 0) < 0) { perror("send"); return 1; }
    /* read HTTP response headers */
    char buf[4096]; size_t bl = 0;
    while (bl < sizeof(buf) - 1) {
        ssize_t n = recv(fd, buf + bl, sizeof(buf) - 1 - bl, 0);
        if (n <= 0) { fprintf(stderr, "handshake failed\n"); return 1; }
        bl += n;
        buf[bl] = 0;
        if (strstr(buf, "\r\n\r\n")) break;
    }
    if (!strstr(buf, "101")) { fprintf(stderr, "no 101: %.200s\n", buf); return 1; }

    for (int i = 1; i < argc; i++) {
        char *msg = malloc(strlen(argv[i]) + 2);
        strcpy(msg, argv[i]);
        strcat(msg, " ");
        if (ws_send(fd, msg, strlen(msg)) < 0) { perror("ws_send"); return 1; }
        free(msg);
        /* collect replies for ~1.5s */
        int idle = 0;
        while (idle < 3) {
            char *p = NULL; size_t pl = 0;
            int rc = ws_recv(fd, &p, &pl, 1500);
            if (rc == -2) { idle++; continue; }
            if (rc != 0) break;
            idle = 0;
            printf("%s\n", p);
            free(p);
        }
    }
    close(fd);
    return 0;
}
