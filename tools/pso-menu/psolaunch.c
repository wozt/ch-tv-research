/* psolaunch - run pso-supervisor standalone, like irserv would.
 *
 * The supervisor expects a connected remote-control socket on a fd
 * passed as argv[2] (normally inherited from irserv). This launcher
 * creates a socketpair, hands one end to the supervisor as that fd,
 * and holds the other end open so the session stays alive until
 * killed. Useful for testing the menu without the Netflix key path.
 *
 * Usage: psolaunch [config.json] [seconds]
 *   default config: /Customer/pso-menu/config.json
 *   default binary: /home/chiq/bin/pso-supervisor
 *   seconds > 0: SIGTERM the supervisor after that delay (clean
 *   session end) — for timed tests. 0/omitted: run until killed.
 *
 * The remote end is never written to, so the menu only leaves via
 * its own exit path or SIGTERM to this process (children get
 * PDEATHSIG through the supervisor anyway).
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
#define DEFAULT_SUPERVISOR "/home/chiq/bin/pso-supervisor"

int main(int argc, char **argv) {
    const char *config = argc > 1 ? argv[1] : DEFAULT_CONFIG;
    int secs = argc > 2 ? atoi(argv[2]) : 0;
    const char *supervisor = getenv("PSO_SUPERVISOR");
    if (!supervisor || !*supervisor) supervisor = DEFAULT_SUPERVISOR;

    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        perror("socketpair");
        return 1;
    }
    pid_t p = fork();
    if (p == 0) {
        close(pair[0]);
        char fd[24];
        snprintf(fd, sizeof fd, "%d", pair[1]);
        execl(supervisor, "pso-supervisor", config, fd, (char *)NULL);
        _exit(127);
    }
    if (p < 0) {
        perror("fork");
        return 1;
    }
    close(pair[1]);
    /* Hold the remote end open and wait: the session lives as long as
       the supervisor does. Reap it so no zombie is left. With a
       duration, SIGTERM the supervisor so its normal session-end
       teardown runs, then keep reaping. */
    int st, status = 1;
    if (secs > 0) {
        for (int i = 0; i < secs * 10; i++) {
            if (waitpid(p, &st, WNOHANG) == p)
                return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
            usleep(100000);
        }
        kill(p, SIGTERM);
    }
    while (waitpid(p, &st, 0) < 0) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}
