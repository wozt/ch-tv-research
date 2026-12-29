#define _GNU_SOURCE
#include "config.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool leaf(const char *v) {
    return v && *v && *v != '.' && !v[strspn(v,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")];
}

static bool under(const char *path, const char *prefix) {
    return path && !strncmp(path, prefix, strlen(prefix)) && leaf(path + strlen(prefix));
}

bool trusted_binary(const char *path) {
    struct stat st;
    char resolved[PATH_MAX];
    return under(path, PSO_HOME "/bin/") && realpath(path, resolved) &&
        !strcmp(path, resolved) && !stat(path, &st) && S_ISREG(st.st_mode) &&
        st.st_uid == geteuid() && !(st.st_mode & 0022) && !access(path, X_OK);
}

static bool number(json_t *o, const char *key, int low, int high) {
    json_t *v = json_object_get(o, key);
    return json_is_integer(v) && json_integer_value(v) >= low && json_integer_value(v) <= high;
}

static bool text(json_t *v, size_t limit) {
    return json_is_string(v) && json_string_length(v) && json_string_length(v) < limit &&
        !strpbrk(json_string_value(v), "\n\r|");
}

static bool valid_app(json_t *a) {
    json_t *args, *env, *value;
    size_t i;
    const char *key;
    if (json_unpack(a, "{s:s,s:b,s:i,s:s,s:s,s:s,s:s,s:s,s:o,s:s,s:o,s:s,s:i,s:s!}",
            "id",&key,"enabled",&(int){0},"position",&(int){0},"name",&key,
            "description",&key,"icon",&key,"category",&key,"executable",&key,
            "arguments",&args,"cwd",&key,"environment",&env,"requires",&key,
            "grace_ms",&(int){0},"on_exit",&key)) return false;
    const char *id = field(a,"id"), *exe = field(a,"executable");
    if (!leaf(id) || strlen(id) >= 64 || id[strspn(id,"abcdefghijklmnopqrstuvwxyz0123456789-_")] ||
        !number(a,"position",1,288) || !number(a,"grace_ms",100,10000) ||
        !text(json_object_get(a,"name"),96) || !text(json_object_get(a,"description"),512) ||
        !text(json_object_get(a,"category"),64) || !under(field(a,"icon"),"assets/tv-apps/") ||
        strlen(field(a,"icon")) >= 256 || !under(exe,PSO_HOME "/bin/") || strlen(exe)>=256 ||
        (strcmp(exe,PSO_HOME "/bin/dfb2i") && !under(exe,PSO_HOME "/bin/pso-app-")) ||
        strcmp(field(a,"cwd"),PSO_HOME) || (*field(a,"requires") && !under(field(a,"requires"),"/dev/")) ||
        (strcmp(field(a,"on_exit"),"restore") && strcmp(field(a,"on_exit"),"close")) ||
        !json_is_array(args) || json_array_size(args)>16 || !json_is_object(env)) return false;
    json_array_foreach(args,i,value) if (!text(value,256)) return false;
    json_object_foreach(env,key,value)
        if ((strcmp(key,"LANG") && strcmp(key,"TZ")) || !text(value,64)) return false;
    if (!strcmp(exe,PSO_HOME "/bin/dfb2i")) {
        const char *expected[] = {"--time","0","--dlid","1"};
        if (json_array_size(args)!=4) return false;
        for (i=0;i<4;i++) if (strcmp(json_string_value(json_array_get(args,i)),expected[i])) return false;
    }
    return true;
}

bool read_config(Session *s, const char *path) {
    json_error_t error;
    struct stat st;
    *s=(Session){0};
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) { perror(path); return false; }
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size>131072 ||
        st.st_uid!=geteuid() || (st.st_mode & 0022)) {
        close(fd);
        fprintf(stderr,"Unsafe config owner, size or permissions: %s\n",path);
        return false;
    }
    s->root=json_loadfd(fd,JSON_REJECT_DUPLICATES,&error);
    close(fd);
    if (!s->root) { fprintf(stderr,"%s:%d: %s\n",path,error.line,error.text); return false; }
    json_t *d,*r,*p,*app,*fx=NULL;
    const char *lang,*preset,*behavior;
    int version,enabled,remote,supervisor,transparent,cyber,crt;
    const char *problem="schema";
    if (json_unpack_ex(s->root,&error,0,"{s:i,s:b,s:o,s:o,s:o,s:o!}",
            "version",&version,"enabled",&enabled,"display",&d,"remote",&r,"supervisor",&p,"apps",&s->apps) ||
        json_unpack_ex(d,&error,0,"{s:s,s:i,s:s,s:i,s:i,s:b,s:b,s:b,s:i,s?:i,s?:o!}",
            "preset",&preset,"theme",&s->theme,"language",&lang,"height",&s->height,
            "fps",&s->rate,"transparent",&transparent,"cyber",&cyber,"crt",&crt,"opacity",&s->opacity,
            "scale",&s->scale,"crtfx",&fx) ||
        json_unpack_ex(r,&error,0,"{s:b,s:i,s:s,s:i,s:i,s:i!}",
            "enabled",&remote,"key",&s->shortcut,"during_app",&behavior,"repeat_delay_ms",&s->delay,
            "repeat_ms",&s->interval,"options_key",&s->options) ||
        json_unpack_ex(p,&error,0,"{s:b,s:s,s:s,s:s,s:s,s:s,s:i,s:i,s:i!}",
            "enabled",&supervisor,"binary",&s->binary,"menu",&s->menu,"assets",&s->assets,
            "state",&s->state,"log",&s->log,"startup_ms",&s->startup,"grace_ms",&s->grace,
            "menu_retries",&s->retries)) { problem=error.text; goto fail; }
    problem="unsupported version or display (CRT not validated on TV)";
    const char *codes[]={"en","fr","de","it","es","pt","ru","ja","ko","zh-cn"};
    while (s->language<10 && strcmp(lang,codes[s->language])) s->language++;
    if (!number(s->root,"version",1,1) || strcmp(preset,"sweetspot") || s->language==10 ||
        !number(d,"theme",0,14) || !number(d,"opacity",0,100) || !number(d,"height",720,1080) ||
        s->scale<0 || s->scale>100 ||
        (s->height!=720 && s->height!=1080) || !number(d,"fps",15,60) ||
        (s->rate!=15 && s->rate!=30 && s->rate!=60)) goto fail;
    problem="remote bindings or timing";
    if (!number(r,"key",1,767) || !number(r,"options_key",1,767) || s->options==s->shortcut ||
        !number(r,"repeat_delay_ms",100,2000) || !number(r,"repeat_ms",50,1000) ||
        (strcmp(behavior,"ignore") && strcmp(behavior,"return"))) goto fail;
    int reserved[]={28,103,105,106,108,116,158,174};
    for (size_t i=0;i<sizeof reserved/sizeof *reserved;i++)
        if (reserved[i]==s->shortcut || reserved[i]==s->options) goto fail;
    problem="supervisor path or policy";
    if (strcmp(s->binary,PSO_HOME "/bin/pso-supervisor") || strcmp(s->menu,PSO_HOME "/bin/pso-menu") ||
        !under(s->assets,PSO_HOME "/lib/pso-menu/") ||
        !under(s->state,PSO_HOME "/pso-menu/") || !under(s->log,PSO_HOME "/pso-menu/") ||
        !strcmp(s->state,s->log) || !number(p,"startup_ms",500,30000) ||
        !number(p,"grace_ms",100,10000) || !number(p,"menu_retries",0,2)) goto fail;
    s->enabled=enabled && remote && supervisor;
    s->ignore=!strcmp(behavior,"ignore");
    s->transparent=transparent;
    s->cyber=cyber;
    s->crt=crt!=0;
    s->crt_scan=s->crt_vig=s->crt_lines=s->crt_curve=s->crt_fringe=s->crt_bloom=0.f;
    if (fx && json_is_object(fx)) {
        json_t *v;
        if ((v=json_object_get(fx,"scan")))   s->crt_scan=(float)json_number_value(v);
        if ((v=json_object_get(fx,"vig")))    s->crt_vig=(float)json_number_value(v);
        if ((v=json_object_get(fx,"lines")))  s->crt_lines=(float)json_number_value(v);
        if ((v=json_object_get(fx,"curve")))  s->crt_curve=(float)json_number_value(v);
        if ((v=json_object_get(fx,"fringe"))) s->crt_fringe=(float)json_number_value(v);
        if ((v=json_object_get(fx,"bloom")))  s->crt_bloom=(float)json_number_value(v);
    }
    problem="invalid application or duplicate id/position";
    if (!json_is_array(s->apps) || json_array_size(s->apps)>288) goto fail;
    size_t i;
    json_array_foreach(s->apps,i,app) {
        if (!valid_app(app)) goto fail;
        for (size_t j=0;j<i;j++) {
            json_t *b=json_array_get(s->apps,j);
            if (!strcmp(field(app,"id"),field(b,"id")) ||
                json_equal(json_object_get(app,"position"),json_object_get(b,"position"))) goto fail;
        }
    }
    return true;
fail:
    fprintf(stderr,"%s: %s\n",path,problem);
    json_decref(s->root);
    s->root=NULL;
    return false;
}

json_t *lookup_app(Session *s,const char *id) {
    size_t i;
    json_t *a;
    json_array_foreach(s->apps,i,a)
        if (!strcmp(field(a,"id"),id) && json_is_true(json_object_get(a,"enabled"))) return a;
    return NULL;
}

bool atomic_save(json_t *obj,const char *path) {
    char dir[PATH_MAX], tmp[PATH_MAX];
    if (snprintf(tmp,sizeof tmp,"%s.XXXXXX",path)>=(int)sizeof tmp) return false;
    strcpy(dir,path);
    char *slash=strrchr(dir,'/');
    if (!slash) return false;
    *slash=0;
    int d=open(dir,O_DIRECTORY|O_RDONLY);
    if (d<0) return false;
    int fd=mkstemp(tmp);
    bool ok=false;
    if (fd>=0) {
        ok=!json_dumpfd(obj,fd,JSON_INDENT(2)) && !fsync(fd);
        if (close(fd)) ok=false;
        if (!ok || rename(tmp,path)) { unlink(tmp); ok=false; }
        else ok=!fsync(d);
    }
    close(d);
    return ok;
}
