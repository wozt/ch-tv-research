/* pso-bench - run pso-menu standalone with PSO_BENCH frame timings.
 *
 * The supervisor clearenv()s the child, so PSO_BENCH can never reach
 * pso-menu through the normal session path. This launcher creates a
 * socketpair, hands one end to pso-menu as PSO_FD and keeps the other
 * end open (no input is ever sent, the menu idles on its start page).
 *
 * Usage: pso-bench [config.json] [seconds]
 *   default config: /Customer/pso-menu/config.json
 *   default binary: /home/chiq/bin/pso-menu
 *   seconds > 0: SIGTERM the menu after that delay (clean exit path,
 *   settings saved). 0/omitted: run until killed.
 *
 * stderr of pso-menu (lap timings + per-frame bench lines) is inherited.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>

#define DEFAULT_CONFIG "/Customer/pso-menu/config.json"
#define DEFAULT_MENU   "/home/chiq/bin/pso-menu"
#define LIB_PATH "/mslib:/mslib/utopia:/config:/mslib/directfb-1.4-0/inputdrivers"

static pid_t child;

static void on_term(int sig) {
    (void)sig;
    if (child > 0) kill(child, SIGTERM);
}

int main(int argc, char **argv) {
    const char *config = argc > 1 ? argv[1] : DEFAULT_CONFIG;
    int secs = argc > 2 ? atoi(argv[2]) : 0;
    const char *menu = getenv("PSO_MENU");
    if (!menu || !*menu) menu = DEFAULT_MENU;

    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        perror("socketpair");
        return 1;
    }
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 1; }
    if (!pid) {
        close(pair[0]);
        char fd[24];
        snprintf(fd, sizeof fd, "%d", pair[1]);
        clearenv();
        setenv("LD_LIBRARY_PATH", LIB_PATH, 1);
        setenv("PSO_FD", fd, 1);
        setenv("PSO_BENCH", "1", 1);
        const char *glow = getenv("PSO_GLOW");
        if (glow) setenv("PSO_GLOW", glow, 1);
        if (chdir("/home/chiq")) { perror("chdir"); _exit(127); }
        execl(menu, menu, config, (char *)NULL);
        perror("exec");
        _exit(127);
    }
    close(pair[1]);
    child = pid;
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    if (secs > 0) {
        usleep((useconds_t)secs * 1000000);
        kill(pid, SIGTERM);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}
