#define _GNU_SOURCE
#include "config.h"
#include "oc.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static Session cfg;
static volatile sig_atomic_t stopping;
static int remote=-1, journal;
static const char *config_path;
static bool smoke;
static bool menu_closed;
static int step;
static long long smoke_limit;

static void stop(int sig) { stopping=sig; }

static long long now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000LL+ts.tv_nsec/1000000;
}

static void event(const char *state,pid_t pid,int status) {
    dprintf(journal,"{\"ms\":%lld,\"event\":\"%s\",\"pid\":%d,\"status\":%d}\n",
            now(),state,pid,status);
}

static void child_error(int sock) {
    send(sock,"ERROR",5,MSG_NOSIGNAL);
    _exit(126);
}

static void execute(json_t *app,int sock,pid_t parent) {
    if (setpgid(0,0) || prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) child_error(sock);
    signal(SIGTERM,SIG_DFL);
    signal(SIGINT,SIG_DFL);
    if (remote>=0) close(remote);
    const char *exe=app?field(app,"executable"):cfg.menu;
    if (!trusted_binary(exe) || chdir(app?field(app,"cwd"):PSO_HOME)) child_error(sock);
    char *args[18]={(char *)exe,NULL};
    if (clearenv() || setenv("LD_LIBRARY_PATH","/mslib:/mslib/utopia:/config:/mslib/directfb-1.4-0/inputdrivers",1))
        child_error(sock);
    /* PSO_FD is set for apps too: the socketpair carries the READY
       handshake and forwarded remote packets ("code value"). The fd
       must survive execve, hence F_SETFD. */
    {
        char fd[24];
        snprintf(fd,sizeof fd,"%d",sock);
        if (fcntl(sock,F_SETFD,0) || setenv("PSO_FD",fd,1)) child_error(sock);
    }
    if (app) {
        size_t i;
        const char *name;
        json_t *v;
        json_array_foreach(json_object_get(app,"arguments"),i,v) args[i+1]=(char *)json_string_value(v);
        json_object_foreach(json_object_get(app,"environment"),name,v)
            if (setenv(name,json_string_value(v),1)) child_error(sock);
    } else {
        if (smoke) setenv("PSO_BENCH","1",1);
#ifndef PSO_TV
        setenv("SDL_VIDEODRIVER","dummy",1);
#endif
        args[1]=(char *)config_path;
    }
    execve(exe,args,environ);
    child_error(sock);
}

/* Reap descendants adopted as a Linux subreaper. Do not restore graphics
   while a child remains, even if it left the original process group. */
static bool drained(pid_t group,int grace) {
    long long deadline=now()+grace;
    bool forced=false,requested=false;
    for (;;) {
        pid_t p=waitpid(-1,NULL,WNOHANG);
        if (p<0 && errno==ECHILD) return true;
        if (p>0 || (p<0 && errno==EINTR)) continue;
        if (p<0) return false;
        if (now()>=deadline) {
            if (forced) return false;
            forced=true;
            deadline=now()+1000;
            kill(-group,SIGKILL);
        } else if (!requested) { kill(-group,SIGTERM); requested=true; }
        usleep(20000);
    }
}

static int run(json_t *app,json_t **next) {
    int pair[2];
    *next=NULL;
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) return -1;
    event(app?"APP_STARTING":"MENU_RESTORING",0,0);
    pid_t parent=getpid(),pid=fork();
    if (!pid) { close(pair[0]); execute(app,pair[1],parent); }
    close(pair[1]);
    int channel=pair[0];
    if (pid<0) { close(channel); return -1; }
    setpgid(pid,pid);
    int grace=app?(int)json_integer_value(json_object_get(app,"grace_ms")):cfg.grace;
    bool ready=false,closing=false,failed=false;
    int status=0;
    long long deadline=now()+cfg.startup;
    long long demo_at=0;
    for (;;) {
        if (smoke && now()>=smoke_limit) stopping=1;
        struct pollfd fds[]={{remote,POLLIN,0},{channel,POLLIN,0}};
        if (poll(fds,2,25)<0 && errno!=EINTR) stopping=1;
        char packet[100];
        if (channel>=0 && fds[1].revents) {
            ssize_t n=recv(channel,packet,sizeof packet-1,MSG_TRUNC);
            if (!n) {
                close(channel);
                channel=-1;
                /* EOF before READY: legacy apps that never speak the
                   protocol still count as running (old behaviour). */
                if (app && !closing && !ready) { ready=true; event("APP_RUNNING",pid,0); }
                else if (!app && !closing) { closing=true; deadline=now()+grace; }
            } else if (n>0 && n<(ssize_t)sizeof packet && !closing) {
                packet[n]=0;
                if (!ready && !strcmp(packet,"READY")) {
                    ready=true;
                    event(app?"APP_RUNNING":"MENU_RUNNING",pid,0);
                } else if (ready && app) {
                    /* Apps may send status/protocol data later; for now
                       anything after READY is informational only. */
                } else if (ready && !strncmp(packet,"RUN ",4) && (*next=lookup_app(&cfg,packet+4))) {
                    closing=true;
                    deadline=now()+grace;
                } else if (!app) failed=true;
            } else if (n<0 && errno==EINTR) continue;
            else failed=true;
        }
        bool terminate=false;
        if (smoke && ready && !closing && !stopping) {
            if (!demo_at) demo_at=now()+1500;
            if (now()>=demo_at) {
                if (step==0 && !app && channel>=0) {
                    if (send(channel,"28 1",4,MSG_NOSIGNAL)==4) step++;
                } else if ((step==1 && app) || (step==2 && !app)) {
                    terminate=true;
                    step++;
                }
                demo_at=smoke_limit;
            }
        }
        if (remote>=0 && fds[0].revents) {
            ssize_t n=recv(remote,packet,sizeof packet-1,MSG_TRUNC);
            if (n<=0 || n>=(ssize_t)sizeof packet) {
                stopping=1;
                close(remote);
                remote=-1;
            } else if (ready && !closing) {
                packet[n]=0;
                int code,value;
                if (sscanf(packet,"%d %d",&code,&value)==2) {
                    if (code==cfg.shortcut) terminate=value==1 && !(app && cfg.ignore);
                    else if (app) {
                        /* 174 stays the session-quit key; every other
                           remote packet is forwarded to the app over
                           PSO_FD so it can implement its own bindings. */
                        if (code==174 && value==1) terminate=true;
                        else if (channel>=0 && send(channel,packet,n,MSG_DONTWAIT|MSG_NOSIGNAL)!=n)
                            stopping=1;
                    }
                    else if (channel>=0 && send(channel,packet,n,MSG_DONTWAIT|MSG_NOSIGNAL)!=n)
                        stopping=1;
                }
            }
        }
        if (!closing && !ready && now()>=deadline) failed=true;
        if (!closing && (stopping || failed || terminate)) {
            if (app) event("APP_STOPPING",pid,0);
            if (!app && terminate) menu_closed=true;
            closing=true;
            deadline=now()+grace;
            kill(pid,SIGTERM);
        }
        if (closing && now()>=deadline) {
            failed=true;
            kill(pid,SIGKILL);
            deadline=now()+1000;
        }
        /* Drain READY/RUN before reaping even a very fast child. */
        if (channel>=0 && !closing) continue;
        pid_t got=waitpid(pid,&status,WNOHANG);
        if (got==pid) break;
        if (got<0 && errno!=EINTR) { stopping=1; failed=true; break; }
    }
    if (channel>=0) close(channel);
    event(WIFSIGNALED(status)?"SIGNAL":"EXIT",pid,WIFSIGNALED(status)?WTERMSIG(status):WEXITSTATUS(status));
    if (!drained(pid,grace)) { stopping=1; return -1; }
    oc_exit(); /* safety net: menu may have died before restoring clocks;
                  respects the cross-process hold flag (until-reboot mode) */
    if (failed || !ready || !WIFEXITED(status) || WEXITSTATUS(status)) return -1;
    return 0;
}

int main(int argc,char **argv) {
    char absolute[PATH_MAX];
    config_path=argc>1?argv[1]:PSO_CONFIG;
    if (*config_path!='/' && !realpath(config_path,absolute)) return 2;
    if (*config_path!='/') config_path=absolute;
    if (!read_config(&cfg,config_path)) return 2;
    if (argc==3 && !strcmp(argv[2],"--check")) { json_decref(cfg.root); return 0; }
    if (!cfg.enabled) return 0;
    /* OC subsystem: capture/verify stock clocks and make sure the ocd
       daemon is running for the whole session (and beyond, for hold
       mode). oc_exit() after each run stays the safety net. */
    oc_init();
    if (argc==3 && !strcmp(argv[2],"--smoke")) {
        if (json_array_size(cfg.apps)!=1 || !lookup_app(&cfg,"interactive-test-pattern") ||
            strcmp(field(json_array_get(cfg.apps,0),"executable"),PSO_HOME "/bin/dfb2i")) return 2;
        smoke=true;
        smoke_limit=now()+24000;
    } else if (argc==3) {
        char *end;
        long fd=strtol(argv[2],&end,10);
        if (*end || fd<3 || fd>65535 || fcntl(fd,F_GETFD)<0) return 2;
        remote=(int)fd;
    } else return 2;
    signal(SIGPIPE,SIG_IGN);
    signal(SIGTERM,stop);
    signal(SIGINT,stop);
    if (prctl(PR_SET_CHILD_SUBREAPER,1)) return 3;
    int lock=open(PSO_HOME "/pso-menu/.lock",O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_RDWR,0600);
    if (lock<0 || flock(lock,LOCK_EX|LOCK_NB)) return 3;
    journal=open(cfg.log,O_CREAT|O_CLOEXEC|O_APPEND|O_WRONLY|O_NOFOLLOW,0600);
    if (journal<0) return 4;
    if (lseek(journal,0,SEEK_END)>1024*1024) {
        char old[4096];
        snprintf(old,sizeof old,"%s.old",cfg.log);
        if (rename(cfg.log,old)) return 4;
        close(journal);
        journal=open(cfg.log,O_CREAT|O_EXCL|O_CLOEXEC|O_WRONLY,0600);
        if (journal<0) return 4;
    }
    int retries=cfg.retries,result=0;
    while (!stopping) {
        json_t *app,*unused;
        if (run(NULL,&app)) {
            if (stopping) break;
            if (menu_closed) { result=5; break; }
            if (retries--<=0) { result=5; break; }
            usleep(300000);
            continue;
        }
        if (stopping || !app) break;
        const char *required=field(app,"requires");
        if (*required && access(required,F_OK)) { event("MISSING_REQUIREMENT",0,errno); continue; }
        if (run(app,&unused)) {
            event("APP_FAILURE",0,0);
            if (smoke) result=6;
        }
        if (!strcmp(field(app,"on_exit"),"close")) break;
    }
    if (smoke && (step!=3 || stopping)) result=6;
    event("SESSION_END",0,result);
    json_decref(cfg.root);
    return result;
}
