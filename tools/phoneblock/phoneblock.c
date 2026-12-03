/* phoneblock - watchdog: block external connections made by STOCK services.
 *
 * Scans /proc/net/tcp every N seconds, maps socket inodes to owning pids,
 * classifies the owner as stock (non-root uid, or root with exe under
 * /applications or /mslib), and adds the remote IP to an iptables
 * PHONEBLOCK chain (DROP on OUTPUT).
 *
 * Private/loopback/link-local/multicast destinations are never blocked,
 * so LAN + internet keep working for everything else.
 *
 * Usage: phoneblock [scan_secs] [iptables_path]
 *   scan_secs    default 5
 *   iptables     default: /home/chiq/iptables, fallback /Customer/iptables, PATH
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "../uartlog/uartlog.h"

#define MAX_CONN   512
#define MAX_BLOCK  1024
#define IPBUF      48

typedef struct { char ip[IPBUF]; unsigned long long ino; } Cand;
static Cand cand[MAX_CONN];
static int  ncand;

static char blocked[MAX_BLOCK][IPBUF];
static int  nblocked;

static char IPT[256] = "";

/* ---------- ip classification ---------- */
static int hexv(int c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
static int is_private4_str(const char *ip){
    unsigned a,b,c,d;
    if(sscanf(ip,"%u.%u.%u.%u",&a,&b,&c,&d)!=4) return 1; /* unparsable: skip */
    if(a==0||a==10||a==127) return 1;
    if(a==169&&b==254) return 1;
    if(a==172&&b>=16&&b<=31) return 1;
    if(a==192&&b==168) return 1;
    if(a>=224) return 1;                 /* multicast + broadcast + reserved */
    return 0;
}
/* /proc/net/tcp rem_address "6402A8C0" -> "<DEVICE_IP>"; 1 if external */
static int parse_rem(const char *hex8, char *out){
    unsigned char b[4];
    for(int i=0;i<4;i++){
        int hi=hexv(hex8[i*2]), lo=hexv(hex8[i*2+1]);
        if(hi<0||lo<0) return 0;
        b[i]=(hi<<4)|lo;
    }
    snprintf(out,IPBUF,"%u.%u.%u.%u",b[3],b[2],b[1],b[0]);
    return !is_private4_str(out);
}
static int already_blocked(const char *ip){
    for(int i=0;i<nblocked;i++) if(!strcmp(blocked[i],ip)) return 1;
    return 0;
}
static void mark_blocked(const char *ip){
    if(nblocked<MAX_BLOCK){ strncpy(blocked[nblocked],ip,IPBUF-1); nblocked++; }
}

/* ---------- iptables ---------- */
static int run_ipt(char *const argv[]){
    pid_t p=fork();
    if(p==0){ execv(IPT,argv); _exit(127); }
    int st; waitpid(p,&st,0);
    return WIFEXITED(st)?WEXITSTATUS(st):-1;
}
/* run iptables with args split from a string */
static int ipt_str(const char *args){
    char buf[512]; strncpy(buf,args,sizeof buf-1); buf[sizeof buf-1]=0;
    char *av[24]; int n=0; char *s=buf;
    while(*s&&n<23){ while(*s==' ')s++; if(!*s)break; av[n++]=s; while(*s&&*s!=' ')s++; if(*s)*s++=0; }
    av[n]=NULL;
    char *full[26]; full[0]=IPT;
    for(int i=0;i<n;i++) full[i+1]=av[i];
    full[n+1]=NULL;
    return run_ipt(full);
}
static void chain_setup(void){
    ipt_str("-N PHONEBLOCK");          /* ignore error if exists */
    ipt_str("-F PHONEBLOCK");          /* fresh chain; blocked[] resets too */
    nblocked=0;
    if(ipt_str("-C OUTPUT -j PHONEBLOCK")!=0)
        ipt_str("-I OUTPUT -j PHONEBLOCK");
}
static void block_ip(const char *ip){
    if(already_blocked(ip)) return;
    char cmd[300];
    snprintf(cmd,sizeof cmd,"-C PHONEBLOCK -d %s -j DROP",ip);
    if(ipt_str(cmd)!=0){               /* rule absent -> add */
        snprintf(cmd,sizeof cmd,"-A PHONEBLOCK -d %s -j DROP",ip);
        if(ipt_str(cmd)==0) { mark_blocked(ip); ulog("phoneblock","BLOCK %s (stock phone-home)",ip); }
    } else mark_blocked(ip);
}

/* ---------- /proc/net/tcp ---------- */
static void scan_tcp(const char *path){
    FILE *f=fopen(path,"r"); if(!f) return;
    char line[512]; int ln=0;
    while(fgets(line,sizeof line,f)&&ncand<MAX_CONN){
        ln++; if(ln==1) continue;
        char *tok[16]; int nt=0; char *s=line;
        while(*s&&nt<16){
            while(*s==' '||*s=='\t')s++;
            if(!*s||*s=='\n')break;
            tok[nt++]=s;
            while(*s&&*s!=' '&&*s!='\t'&&*s!='\n')s++;
            if(*s)*s++=0;
        }
        if(nt<10) continue;
        /* tok[3]=st, tok[2]=rem addr, tok[9]=inode */
        if(!strcmp(tok[3],"0A")) continue;          /* LISTEN */
        unsigned long long ino=strtoull(tok[9],NULL,10); if(!ino) continue;
        char *colon=strchr(tok[2],':'); if(!colon) continue;
        long port=strtol(colon+1,NULL,16); if(port==53) continue; /* DNS/TCP */
        char ip[IPBUF]; if(!parse_rem(tok[2],ip)) continue;
        strncpy(cand[ncand].ip,ip,IPBUF-1); cand[ncand].ino=ino; ncand++;
    }
    fclose(f);
}

/* ---------- process classification ---------- */
static int is_stock_pid(pid_t pid){
    char p[64], l[256];
    snprintf(p,sizeof p,"/proc/%d/status",pid);
    FILE *f=fopen(p,"r"); if(!f) return 0;
    unsigned uid=0; int got=0;
    while(fgets(l,sizeof l,f)){
        if(!strncmp(l,"Uid:",4)){ if(sscanf(l+4,"%u",&uid)==1) got=1; break; }
    }
    fclose(f); if(!got) return 0;
    if(uid!=0) return 1;                          /* any service account = stock */
    snprintf(p,sizeof p,"/proc/%d/exe",pid);
    char ex[512]; ssize_t n=readlink(p,ex,sizeof ex-1);
    if(n<=0) return 0; ex[n]=0;
    return !strncmp(ex,"/applications/",14) || !strncmp(ex,"/mslib/",7);
}
static void scan_fds(void){
    DIR *d=opendir("/proc"); if(!d) return;
    struct dirent *e;
    while((e=readdir(d))){
        if(e->d_name[0]<'0'||e->d_name[0]>'9') continue;
        pid_t pid=atoi(e->d_name);
        if(!is_stock_pid(pid)) continue;
        char fd[128]; snprintf(fd,sizeof fd,"/proc/%d/fd",pid);
        DIR *dd=opendir(fd); if(!dd) continue;
        struct dirent *x;
        while((x=readdir(dd))){
            if(x->d_name[0]=='.') continue;
            char l[300],t[80];
            snprintf(l,sizeof l,"%s/%s",fd,x->d_name);
            ssize_t n=readlink(l,t,sizeof t-1);
            if(n<=0) continue; t[n]=0;
            if(strncmp(t,"socket:[",8)) continue;
            unsigned long long ino=strtoull(t+8,NULL,10);
            for(int i=0;i<ncand;i++)
                if(cand[i].ino==ino) block_ip(cand[i].ip);
        }
        closedir(dd);
    }
    closedir(d);
}

static void pick_iptables(int argc,char**argv){
    static const char *cands[]={"/home/chiq/iptables","/Customer/iptables","iptables",NULL};
    if(argc>2){ strncpy(IPT,argv[2],sizeof IPT-1); return; }
    for(int i=0;cands[i];i++)
        if(access(cands[i],X_OK)==0){ strncpy(IPT,cands[i],sizeof IPT-1); return; }
    strcpy(IPT,"iptables");
}

int main(int argc,char**argv){
    int secs=5; if(argc>1) secs=atoi(argv[1]); if(secs<1) secs=1;
    pick_iptables(argc,argv);
    setenv("XTABLES_LOCKFILE","/tmp/xtables.lock",1);
    chain_setup();
    ulog_init();
    ulogc(UL_BG_ORANGE,"phoneblock","started iptables=%s scan=%ds",IPT,secs);
    for(;;){
        ncand=0;
        scan_tcp("/proc/net/tcp");
        if(ncand) scan_fds();
        sleep(secs);
    }
    return 0;
}
