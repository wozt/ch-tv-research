/*
 * ulog - CLI frontend for uartlog.h (shell scripts / FastLogo).
 *
 *   ulog <tag> <message...>            -> rose bar
 *   ulog -b <bgcode> <tag> <msg...>    -> custom 256-color background
 *
 * bgcode examples: 48\;5\;205 (rose), 48\;5\;31 (cyan), 48\;5\;220 ...
 * or shorthand names: rose cyan yellow green purple orange blue red
 */
#include <stdio.h>
#include <string.h>
#include "uartlog.h"

int main(int argc, char **argv)
{
    const char *bg = UL_BG_ROSE;
    int i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-b")) {
        const char *b = argv[i + 1];
        if (!strcmp(b, "rose")) bg = UL_BG_ROSE;
        else if (!strcmp(b, "cyan")) bg = UL_BG_CYAN;
        else if (!strcmp(b, "yellow")) bg = UL_BG_YELLOW;
        else if (!strcmp(b, "green")) bg = UL_BG_GREEN;
        else if (!strcmp(b, "purple")) bg = UL_BG_PURPLE;
        else if (!strcmp(b, "orange")) bg = UL_BG_ORANGE;
        else if (!strcmp(b, "blue")) bg = UL_BG_BLUE;
        else if (!strcmp(b, "red")) bg = UL_BG_RED;
        else bg = b; /* raw "48;5;N" */
        i += 2;
    }
    if (i >= argc) {
        fprintf(stderr, "usage: ulog [-b color] <tag> <message...>\n");
        return 2;
    }
    const char *tag = argv[i++];
    char msg[512] = "";
    for (; i < argc; i++) {
        if (i > 1 && argv[i - 1][0]) strncat(msg, " ", sizeof msg - strlen(msg) - 1);
        strncat(msg, argv[i], sizeof msg - strlen(msg) - 1);
    }
    ulog_init();
    ulogc(bg, tag, "%s", msg);
    return 0;
}
