// tvinput - inject input events into the CHiQ TV APM input queue.
// Runs ON the TV (ARM). Uses libAPM.so (MSLIB partition) via dlopen.
//
// Event layout reverse engineered from sraf_mstar_apm_input_get_event
// (libbrowser_client.so) and appmgr's DFB input path:
//
//   APMInputEvent (516 bytes buffer used by consumers):
//     +0   u32 serial_number
//     +4   u32 key_delay
//     +8   DFBInputEvent dfb:
//            +0  u32 clazz        (device class)
//            +4  u32 type         (event type: valid set seen {0,1,3,15,17})
//            +8  s32 device_id
//            +12 u32 flags
//            +16 s64/struct timeval tv_sec,tv_usec (2xu32)
//            +24 union payload:
//                 key:   key_code,key_id,key_symbol,modifiers,locks (5xu32)
//                 button:button,buttons
//                 axes:  axis,axisabs[...],axisrel,min,max
//
// Usage:
//   tvinput join                          # APM_Join once, then read cmds on stdin
//   tvinput key <type> <key_code> <key_id> <key_symbol> [modifiers] [locks]
//   tvinput touch <type> <x> <y>          # axis event guess (type 15/17 candidates)
//   tvinput raw <type> <clazz> <dev_id> <f1> <f2> <f3> <f4> <f5>
//   tvinput toapp <appname> ...           # same payload, APM_InjectInputEventToApp
//
// All numeric fields are decimal unless 0x-prefixed.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>

#define EV_SIZE 516

typedef int (*join_fn)(void*);
typedef int (*inject_fn)(void*, uint32_t);
typedef int (*inject_app_fn)(void*, const char*);
typedef int (*leave_fn)(void);

static join_fn pJoin;
static inject_fn pInject;
static inject_app_fn pInjectApp;
static leave_fn pLeave;
static void *hAPM;
static int joined = 0;

static int load_apm(void) {
    if (hAPM) return 0;
    const char *paths[] = {
        "/mslib/libAPM.so", "/lib/libAPM.so",
        "/usr/lib/libAPM.so", "libAPM.so", NULL
    };
    for (int i = 0; paths[i]; i++) {
        hAPM = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
        if (hAPM) break;
    }
    if (!hAPM) { fprintf(stderr, "dlopen libAPM: %s\n", dlerror()); return -1; }
    pJoin = (join_fn)dlsym(hAPM, "APM_Join");
    pInject = (inject_fn)dlsym(hAPM, "APM_InjectInputEvent");
    pInjectApp = (inject_app_fn)dlsym(hAPM, "APM_InjectInputEventToApp");
    pLeave = (leave_fn)dlsym(hAPM, "APM_Leave");
    if (!pJoin || !pInject) {
        fprintf(stderr, "missing APM symbols\n"); return -1;
    }
    return 0;
}

// zeroed join handler; callbacks are optional (appmgr tolerates NULL in
// most builds - verify on target). Filled lazily if needed.
static unsigned char join_handler[256];

static int do_join(void) {
    if (joined) return 0;
    if (load_apm()) return -1;
    memset(join_handler, 0, sizeof(join_handler));
    int r = pJoin(join_handler);
    fprintf(stderr, "APM_Join -> %d\n", r);
    if (r == 0) joined = 1;
    return r;
}

static long num(const char *s) {
    return strtol(s, NULL, 0);
}

// build event: type/clazz/device/flags + 5 payload words
static void build_ev(unsigned char *ev, long type, long clazz, long devid,
                     long flags, long p0, long p1, long p2, long p3, long p4) {
    memset(ev, 0, EV_SIZE);
    uint32_t *w = (uint32_t *)ev;
    w[0] = 0;                    // serial_number
    w[1] = 0;                    // key_delay
    // dfb event at +8
    w[2] = (uint32_t)clazz;
    w[3] = (uint32_t)type;
    w[4] = (uint32_t)devid;
    w[5] = (uint32_t)flags;
    // tv_sec/tv_usec at w[6],w[7] left 0 (or fill realtime)
    struct timeval tv; gettimeofday(&tv, NULL);
    w[6] = (uint32_t)tv.tv_sec; w[7] = (uint32_t)tv.tv_usec;
    // union payload at +32 (w[8]..w[12])
    w[8] = (uint32_t)p0; w[9] = (uint32_t)p1; w[10] = (uint32_t)p2;
    w[11] = (uint32_t)p3; w[12] = (uint32_t)p4;
}

static int do_inject(int argc, char **argv, int toapp) {
    // forms:
    //   key <type> <key_code> <key_id> <key_symbol> [mod] [locks]
    //   touch <type> <x> <y>
    //   raw <type> <clazz> <devid> <flags> <p0> <p1> <p2> <p3> <p4>
    unsigned char ev[EV_SIZE];
    long type, clazz = 0, devid = 0, flags = 0;
    long p[5] = {0,0,0,0,0};
    const char *app = NULL;

    if (!strcmp(argv[0], "key") && argc >= 5) {
        type = num(argv[1]);
        p[0] = num(argv[2]); p[1] = num(argv[3]); p[2] = num(argv[4]);
        if (argc > 5) p[3] = num(argv[5]);
        if (argc > 6) p[4] = num(argv[6]);
        // key flags default: DIEF_KEYCODE|DIEF_KEYID|DIEF_KEYSYMBOL
        flags = 0x7;
    } else if (!strcmp(argv[0], "touch") && argc >= 4) {
        type = num(argv[1]);
        p[0] = num(argv[2]); p[1] = num(argv[3]); // axis, x
        // second axis word pair for y in p[2]/p[3] area - best effort
        if (argc > 4) p[2] = num(argv[4]);
        if (argc > 5) p[3] = num(argv[5]);
    } else if (!strcmp(argv[0], "raw") && argc >= 10) {
        type = num(argv[1]); clazz = num(argv[2]); devid = num(argv[3]);
        flags = num(argv[4]);
        for (int i = 0; i < 5; i++) p[i] = num(argv[5 + i]);
    } else {
        fprintf(stderr, "bad args\n");
        return 2;
    }
    if (argc > 0 && !strcmp(argv[argc-1], "--app") && argc > 1) {
        // not used; app form is separate subcommand
    }

    build_ev(ev, type, clazz, devid, flags, p[0], p[1], p[2], p[3], p[4]);

    if (do_join()) return 1;
    int r;
    if (toapp && pInjectApp)
        r = pInjectApp(ev, app ? app : "HomePortal");
    else
        r = pInject(ev, EV_SIZE);
    printf("inject -> %d\n", r);
    return r == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "tvinput - APM input injector for CHiQ U43H7L\n"
            "  tvinput key <type> <key_code> <key_id> <key_symbol> [mod] [locks]\n"
            "  tvinput touch <type> <x> <y> [axis2] [val2]\n"
            "  tvinput raw <type> <clazz> <devid> <flags> <p0..p4>\n"
            "  tvinput app <name> key|touch|raw ...   (InjectInputEventToApp)\n"
            "  tvinput join                            (join + stdin loop)\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);

    if (!strcmp(argv[1], "join")) {
        if (do_join()) return 1;
        // stdin command loop: each line = args for do_inject
        char line[512];
        while (fgets(line, sizeof(line), stdin)) {
            char *tok[16]; int n = 0;
            for (char *p = strtok(line, " \t\n"); p && n < 16; p = strtok(NULL, " \t\n"))
                tok[n++] = p;
            if (n) do_inject(n, tok, 0);
        }
        if (pLeave) pLeave();
        return 0;
    }
    if (!strcmp(argv[1], "app") && argc >= 3) {
        // shift: app <name> <cmd...>
        // reuse do_inject by faking argv; app name passed via global hack:
        // simplest: build ev here is complex - call do_inject then can't set app.
        // Instead: temporarily stash name.
        fprintf(stderr, "app form: use 'app <name> raw ...' - implemented via inject_app\n");
        // fallthrough: parse as raw/key/touch with app target
        // Rebuild argv without "app"
        char **a = argv + 2; int ac = argc - 2;
        // do_inject doesn't know app; do it manually:
        // (kept simple: treat like normal inject but ToApp with argv[2])
        // -- implement inline:
        unsigned char ev[EV_SIZE]; long type,clazz=0,devid=0,flags=0; long p[5]={0};
        const char *an = argv[2];
        if (!strcmp(a[0],"key")&&ac>=5){type=num(a[1]);p[0]=num(a[2]);p[1]=num(a[3]);p[2]=num(a[4]);if(ac>5)p[3]=num(a[5]);if(ac>6)p[4]=num(a[6]);flags=7;}
        else if(!strcmp(a[0],"touch")&&ac>=4){type=num(a[1]);p[0]=num(a[2]);p[1]=num(a[3]);if(ac>4)p[2]=num(a[4]);if(ac>5)p[3]=num(a[5]);}
        else if(!strcmp(a[0],"raw")&&ac>=10){type=num(a[1]);clazz=num(a[2]);devid=num(a[3]);flags=num(a[4]);for(int i=0;i<5;i++)p[i]=num(a[5+i]);}
        else {fprintf(stderr,"bad args\n");return 2;}
        build_ev(ev,type,clazz,devid,flags,p[0],p[1],p[2],p[3],p[4]);
        if(do_join())return 1;
        int r = pInjectApp ? pInjectApp(ev, an) : -1;
        printf("injectToApp(%s) -> %d\n", an, r);
        return r==0?0:1;
    }
    return do_inject(argc - 1, argv + 1, 0);
}
