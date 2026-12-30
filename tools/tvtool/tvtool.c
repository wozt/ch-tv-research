/* tvtool - unified CHiQ U43H7L debug console (GTK3 + VTE)
 * Tabs: UART | Shell TCP | WebUI | Presets
 * Minimal RFC6455 client for MStar WebUI :3697 (subprotocol mstar-webui-c2s).
 */
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <vte/vte.h>
#include <termios.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <locale.h>
#include <time.h>
#include <stdarg.h>
#include <libgen.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/file.h>
#include <signal.h>
#include <glob.h>

#define TV_IP "<DEVICE_IP>"
#define LOG_PATH "tvtool_session.log"
#define LOG_MAX (4*1024*1024) /* rotate at 4MB -> .1 */
static FILE *logf;
static void log_open(void){
    struct stat st;
    if(stat(LOG_PATH,&st)==0&&st.st_size>LOG_MAX){
        char old[64];snprintf(old,sizeof old,"%s.1",LOG_PATH);
        rename(LOG_PATH,old);
    }
    logf=fopen(LOG_PATH,"ab");
}

static void scan_uboot_rx(const char *buf, gsize n);
static void diff_uart_rx(const char *buf, gsize n);
static void uart_buf_add(const char *s, size_t n);
static void tcp_buf_add(const char *s, size_t n);
static void spam_start(void);
static void spam_stop(void);
static void expect_check_buf(void);
static void ctl_reply(int fd,const char*fmt,...);
static GPtrArray *g_seq; static char g_seq_msg[512]; /* fwd: defined in seq engine */
static char g_dif_msg[512]; /* fwd: defined in diff engine */
static GtkWidget *g_uart_term; static VteTerminal* term_of(GtkWidget*w);
static GtkWidget *g_uart_status; static char *find_uart_dev(void);
static int tcp_probe22(const char*ip); /* fwd: defined near reboot_tv */
static const char *poweroff_tv(void);  /* fwd */
static void log_raw(const char *tag, const char *s, gsize n){
    if(!logf) log_open();
    if(logf){ fprintf(logf,"[%s] ",tag); fwrite(s,1,n,logf); fputc('\n',logf); fflush(logf); }
}

/* =================== serial / TCP console =================== */
static gboolean tcp_reconnect_try(gpointer _);
static gboolean uart_reconnect_try(gpointer _);
static GtkWidget *g_tcp_auto=NULL;
static char g_tcp_host[256]="";
static int g_tcp_port=2323;

typedef struct Conn {
    char kind[8];
    int fd;
    GIOChannel *chan;
    guint watch;
    VteTerminal *term;
    GtkWidget *status;
    gboolean alive;
} Conn;
static void conn_close(Conn*c);
static void conn_kill(Conn*c);
static Conn *g_uart, *g_tcp; /* tentative defs — real decls below */

static gboolean conn_io(GIOChannel *ch, GIOCondition cond, gpointer data){
    Conn *c=data;
    if(cond & G_IO_IN){
        gchar buf[65536]; gsize n=0;
        GIOStatus st=g_io_channel_read_chars(ch,buf,sizeof buf,&n,NULL);
        if(st==G_IO_STATUS_NORMAL && n>0){
            if(c->term)vte_terminal_feed(c->term,buf,n);
            if(!strcmp(c->kind,"uart")){ uart_buf_add(buf,n); scan_uboot_rx(buf,n); diff_uart_rx(buf,n); }
            else if(!strcmp(c->kind,"tcp")){ tcp_buf_add(buf,n); }
            log_raw(c->kind,buf,n);
        } else if(st!=G_IO_STATUS_AGAIN){
            conn_kill(c);
            return G_SOURCE_REMOVE;
        }
        return G_SOURCE_CONTINUE;
    }
    if(cond & (G_IO_HUP|G_IO_ERR|G_IO_NVAL)){
        conn_kill(c);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}
static void conn_attach(Conn *c,int fd,const char*kind,VteTerminal*t,GtkWidget*st){
    memset(c,0,sizeof *c); c->fd=fd; strncpy(c->kind,kind,7);
    c->term=t;c->status=st;c->alive=TRUE;
    c->chan=g_io_channel_unix_new(fd);
    g_io_channel_set_encoding(c->chan,NULL,NULL);
    c->watch=g_io_add_watch(c->chan,G_IO_IN|G_IO_HUP|G_IO_ERR,conn_io,c);
}
/* dead-link path: feed the marker, arm reconnect, then REALLY close the
 * Conn (watch+fd+channel) — previously the fd/channel leaked on every
 * drop, which let stale descriptors pile up across USB re-enumerations. */
static void conn_kill(Conn*c){
    if(c->term)vte_terminal_feed(c->term,"\r\n*** link closed ***\r\n",25);
    c->alive=FALSE;
    if(c->status)gtk_label_set_text(GTK_LABEL(c->status),"closed");
    if(!strcmp(c->kind,"tcp")&&g_tcp_host[0]&&g_tcp_auto&&
       gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(g_tcp_auto)))
        g_timeout_add_seconds(5,tcp_reconnect_try,NULL);
    if(!strcmp(c->kind,"uart"))
        g_timeout_add_seconds(5,uart_reconnect_try,NULL);
    if(!strcmp(c->kind,"uart")&&g_uart==c)g_uart=NULL;
    if(!strcmp(c->kind,"tcp")&&g_tcp==c)g_tcp=NULL;
    conn_close(c);
}
static Conn *conn_new_uart(const char*dev,VteTerminal*t,GtkWidget*st){
    int fd=open(dev,O_RDWR|O_NOCTTY|O_NONBLOCK); if(fd<0)return NULL;
    struct termios a; tcgetattr(fd,&a);
    cfmakeraw(&a); cfsetispeed(&a,B115200); cfsetospeed(&a,B115200);
    a.c_cflag|=CS8|CREAD|CLOCAL; a.c_cflag&=~(PARENB|CSTOPB|CRTSCTS);
    a.c_cc[VMIN]=0;a.c_cc[VTIME]=0; tcsetattr(fd,TCSANOW,&a);
    tcflush(fd,TCIFLUSH); /* drop stale RX buffered while the adapter was gone */
    Conn*c=g_new0(Conn,1); conn_attach(c,fd,"uart",t,st); return c;
}
static Conn *conn_new_tcp(const char*host,int port,VteTerminal*t,GtkWidget*st){
    int fd=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in a={0}; a.sin_family=AF_INET;a.sin_port=htons(port);
    if(!host||!*host)host=TV_IP;
    if(inet_pton(AF_INET,host,&a.sin_addr)<1){close(fd);return NULL;}
    fcntl(fd,F_SETFL,O_NONBLOCK);
    int rc=connect(fd,(void*)&a,sizeof a);
    if(rc<0&&errno==EINPROGRESS){
        fd_set wf;FD_ZERO(&wf);FD_SET(fd,&wf);
        struct timeval tv={3,0};
        if(select(fd+1,NULL,&wf,NULL,&tv)<=0||(getsockopt(fd,SOL_SOCKET,SO_ERROR,&rc,&(int){sizeof rc})<0)||rc){close(fd);return NULL;}
    }else if(rc<0){close(fd);return NULL;}
    /* keep O_NONBLOCK: the gio watch reads on this fd — a blocking fd
     * stalls the whole main loop in read() when the watch fires early */
    fcntl(fd,F_SETFL,O_NONBLOCK);
    Conn*c=g_new0(Conn,1); conn_attach(c,fd,"tcp",t,st); return c;
}
static void conn_send(Conn*c,const char*s){
    if(!c||!c->alive)return;
    g_io_channel_write_chars(c->chan,s,(gssize)strlen(s),NULL,NULL);
    g_io_channel_flush(c->chan,NULL);
    log_raw(">>>",s,strlen(s));
}
static void conn_close(Conn*c){
    if(!c)return;
    if(c->watch)g_source_remove(c->watch);
    if(c->chan){g_io_channel_shutdown(c->chan,TRUE,NULL);g_io_channel_unref(c->chan);}
    if(c->fd>=0)close(c->fd);
    g_free(c);
}

/* =================== UART RX buffer + CLI control socket =================== */
#define UART_BUF_CAP (1<<20)
static char g_uart_buf[UART_BUF_CAP];
static size_t g_uart_len=0;
static GtkTextBuffer *g_preset_buf=NULL; /* mirror of UART RX for Presets tab */
static GtkWidget *g_preset_view=NULL;
/* sanitize arbitrary UART bytes into valid UTF-8 for GtkTextBuffer insert
 * (raw binary RX was triggering g_utf8_validate assertions). */
static gchar *utf8_sanitize(const char *s,size_t n){
    GString *o=g_string_sized_new(n+16);
    const char *p=s,*end=s+n;
    while(p<end){
        const char *bad=NULL;
        if(g_utf8_validate(p,(gssize)(end-p),&bad)){
            g_string_append_len(o,p,(gsize)(end-p));break;
        }
        if(bad==NULL)bad=end;
        if(bad>p)g_string_append_len(o,p,(gsize)(bad-p)); /* valid prefix */
        g_string_append(o,"\xEF\xBF\xBD"); /* U+FFFD for the bad char */
        /* skip the offending sequence: lead byte decides its length */
        guchar c=(guchar)*bad;
        int skip=(c&0xC0)==0x80?1:(c<0x80?1:(c<0xE0?2:(c<0xF0?3:4)));
        p=bad+skip; if(p>end)p=end;
    }
    return g_string_free(o,FALSE);
}
static void uart_buf_add(const char*s,size_t n){
    if(g_uart_len+n>=UART_BUF_CAP){ /* drop oldest half */
        size_t keep=UART_BUF_CAP/2;
        memmove(g_uart_buf,g_uart_buf+g_uart_len-keep,keep);
        g_uart_len=keep;
    }
    memcpy(g_uart_buf+g_uart_len,s,n);g_uart_len+=n;
    if(g_preset_buf){
        GtkTextIter end;gtk_text_buffer_get_end_iter(g_preset_buf,&end);
        gchar *clean=utf8_sanitize(s,n);
        gtk_text_buffer_insert(g_preset_buf,&end,clean,-1);
        g_free(clean);
        GtkTextIter st;gtk_text_buffer_get_start_iter(g_preset_buf,&st);
        GtkTextIter cut;gtk_text_buffer_get_iter_at_offset(g_preset_buf,&cut,200000);
        gtk_text_buffer_delete(g_preset_buf,&st,&cut);
        if(g_preset_view){
            GtkTextIter e2;gtk_text_buffer_get_end_iter(g_preset_buf,&e2);
            gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(g_preset_view),&e2,0.0,FALSE,0.0,1.0);
        }
    }
    expect_check_buf();
}

/* TCP shell RX ring — scanned by expect, not exposed via recv/tail */
#define TCP_BUF_CAP (256*1024)
static char g_tcp_buf[TCP_BUF_CAP];static size_t g_tcp_len=0;
static void tcp_buf_add(const char*s,size_t n){
    if(g_tcp_len+n>=TCP_BUF_CAP){size_t keep=TCP_BUF_CAP/2;
        memmove(g_tcp_buf,g_tcp_buf+g_tcp_len-keep,keep);g_tcp_len=keep;}
    memcpy(g_tcp_buf+g_tcp_len,s,n);g_tcp_len+=n;
    expect_check_buf();
}

/* ---- expect: async wait-for-pattern on UART stream (for tvctl scripting) ---- */
typedef struct{int fd;char pat[96];gint64 deadline;}ExpectReq;
static ExpectReq g_expects[8];static int g_nexp=0;static guint g_exp_tid=0;
static void expect_del(int i){
    if(i<g_nexp-1)memmove(&g_expects[i],&g_expects[i+1],(g_nexp-i-1)*sizeof(ExpectReq));
    g_nexp--;
}
static gboolean expect_tick(gpointer _){
    (void)_;
    gint64 now=g_get_monotonic_time()/1000;
    for(int i=0;i<g_nexp;){
        if(now>g_expects[i].deadline){ctl_reply(g_expects[i].fd,"TIMEOUT\n");expect_del(i);}
        else i++;
    }
    if(!g_nexp&&g_exp_tid){g_source_remove(g_exp_tid);g_exp_tid=0;}
    return G_SOURCE_CONTINUE;
}
static void expect_scan(const char*buf,size_t len,int i){
    size_t pl=strlen(g_expects[i].pat);
    if(pl&&memmem(buf,len,g_expects[i].pat,pl)){
        ctl_reply(g_expects[i].fd,"FOUND %s\n",g_expects[i].pat);
        expect_del(i);
    }
}
static void expect_check_buf(void){
    if(!g_nexp)return;
    for(int i=0;i<g_nexp;){
        expect_scan(g_uart_buf,g_uart_len,i);
        if(i<g_nexp)expect_scan(g_tcp_buf,g_tcp_len,i);
        if(i<g_nexp)i++;
    }
    if(!g_nexp&&g_exp_tid){g_source_remove(g_exp_tid);g_exp_tid=0;}
}
static void expect_add(int fd,const char*pat,double timeout_s){
    if(g_nexp>=8){ctl_reply(fd,"ERR too many pending expects\n");return;}
    ExpectReq*e=&g_expects[g_nexp++];
    e->fd=fd;e->deadline=g_get_monotonic_time()/1000+(gint64)(timeout_s*1000);
    snprintf(e->pat,sizeof e->pat,"%s",pat);
    if(!g_exp_tid)g_exp_tid=g_timeout_add(500,expect_tick,NULL);
    /* already in buffer? */
    expect_check_buf();
}

static const char *CTL_SOCK="/tmp/tvtool.sock";

/* validated custom-rootfs bootargs (p21 ext4 root) — see UNBRICK.md */
#define OAD_ROOTFS_BA "vmalloc=450M console=ttyS0,115200 loglevel=8 ignore_loglevel root=/dev/mmcblk0p21 rootfstype=ext4 rw rootwait init=/init delaylogo=true CLOSE_BOOTLOGO bootlogo_dfblayer=2 panel_path=/ BRICK_TERMINATOR_SPI_STATUS_OFFSET=00173E00 cusdata_projectid=73 LX_MEM=0x5400000 LX_MEM2=0x37100000,0x21E00000 EMAC_MEM=0x100000 PM51_ADDR=0x20010000 PM51_LEN=0x10000 tee_mode=optee SAR5=ON BOOTLOGO_IN_MBOOT ENV_VAR_OFFSET=0x0 ENV_VAR_SIZE=0x10000 ENV=EMMC SECURITY=ON MIRROR=0"
static int g_ctl_fd=-1;
static void ctl_server_start(void);

/* forward decls for symbols defined later in the file */
typedef struct Ws Ws;
typedef struct Conn Conn;
static Conn *g_uart, *g_tcp;
static Ws *g_ws;
static gboolean g_ub_prompt;
static int g_mboot_loop=0; /* consecutive "Panel init first!!" hits — warm-reboot hazard */
static gboolean g_autopatch=FALSE;   /* auto PATCH AUTH on U-Boot prompt */
static gboolean g_autopatch_done=FALSE;
static gboolean g_go_custom=FALSE;   /* armed: reboot -> U-Boot prompt -> custom rootfs boot */
static gboolean g_go_stock=FALSE;    /* armed: reboot -> U-Boot prompt -> stock fullboot seq */
static guint g_spam_tid;
static GtkWidget *g_seq_status;
static void seq_add(const char*,int,long);
static void self_exe(char*,size_t);
static void seq_clear(void);
static void seq_start(void);
static int seq_busy(void);
static void seq_status(const char*,...);
static gboolean spam_tick(gpointer);
static void preset_flash_abs(const char*,const char*);
static const char *reboot_tv(void);
static void status_bar_msg(const char*,...);
static void queue_patch_seq(void);
static void queue_boot_oad(const char*,const char*,const char*);
static void queue_fullboot_seq(void);
static void on_full_boot_exec(GtkButton*,gpointer);

static void ctl_reply(int fd,const char*fmt,...){
    char b[8192];va_list ap;va_start(ap,fmt);int n=vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
    if(n>0)send(fd,b,n,MSG_NOSIGNAL);
}

/* forward decls for cmds implemented later in file */
static gboolean spam_tick(gpointer _);

/* queue the runtime auth-bypass patch sequence (DRAM only, lost on reboot) */
static void queue_patch_seq(void){
    seq_clear();
    seq_add("md.l 0x2354a71c 2",1,0);
    seq_add("mw.l 0x2354a71c 0xe3a00000",1,0);
    seq_add("mw.l 0x2354a720 0xe12fff1e",1,0);
    seq_add("md.l 0x2354a71c 2",1,0);
}

static void ctl_do(int fd,char*line){
    while(*line==' '||*line=='\t')line++;
    char*sp=line;while(*sp&&*sp!=' '&&*sp!='\t')sp++;
    char save=0;if(*sp){save=*sp;*sp=0;sp++;while(*sp==' '||*sp=='\t')sp++;}
    if(!strcmp(line,"ping")){ctl_reply(fd,"pong\n");return;}
    if(!strcmp(line,"status")){
        ctl_reply(fd,"uart=%s tcp=%s ws=%s prompt=%d spam=%d buf=%zu loop=%d\n",
            (g_uart&&g_uart->alive)?"open":"closed",
            (g_tcp&&g_tcp->alive)?"open":"closed",
            g_ws?"open":"closed",(int)g_ub_prompt,(int)(g_spam_tid!=0),g_uart_len,g_mboot_loop);
        return;
    }
    if(!strcmp(line,"send")){
        if(!g_uart||!g_uart->alive){ctl_reply(fd,"ERR no uart\n");return;}
        char b[4096];snprintf(b,sizeof b,"%s\r",sp);
        if(g_uart_term)vte_terminal_feed(term_of(g_uart_term),"\r\n[ctl] ",7),vte_terminal_feed(term_of(g_uart_term),sp,strlen(sp));
        conn_send(g_uart,b);ctl_reply(fd,"OK\n");return;
    }
    if(!strcmp(line,"raw")){
        if(!g_uart||!g_uart->alive){ctl_reply(fd,"ERR no uart\n");return;}
        conn_send(g_uart,sp);ctl_reply(fd,"OK\n");return;
    }
    if(!strcmp(line,"recv")){
        if(g_uart_len)send(fd,g_uart_buf,g_uart_len,MSG_NOSIGNAL);
        ctl_reply(fd,"\n<<<EOF>>>\n");return;
    }
    if(!strcmp(line,"tail")){
        long n=sp&&*sp?strtol(sp,NULL,0):4096;
        if(n<0)n=0;if((size_t)n>g_uart_len)n=g_uart_len;
        if(n)send(fd,g_uart_buf+g_uart_len-n,n,MSG_NOSIGNAL);
        ctl_reply(fd,"\n<<<EOF>>>\n");return;
    }
    if(!strcmp(line,"dump")&&sp){
        /* dump <abspath> — write UART RX buffer to file (works headless) */
        FILE*o=fopen(sp,"wb");
        if(!o){ctl_reply(fd,"ERR cannot write %s\n",sp);return;}
        if(g_uart_len)fwrite(g_uart_buf,1,g_uart_len,o);
        fclose(o);
        ctl_reply(fd,"OK dumped %zu bytes -> %s\n",g_uart_len,sp);return;
    }
    if(!strcmp(line,"patch")){
        if(!g_uart||!g_uart->alive){ctl_reply(fd,"ERR no uart\n");return;}
        queue_patch_seq();
        if(g_seq_status)gtk_label_set_text(GTK_LABEL(g_seq_status),"auth patch queued (ctl)");
        seq_start();ctl_reply(fd,"OK patch queued\n");return;
    }
    if(!strcmp(line,"autopatch")){
        if(sp&&!strcmp(sp,"on")){g_autopatch=TRUE;g_autopatch_done=FALSE;ctl_reply(fd,"OK autopatch=1\n");}
        else if(sp&&!strcmp(sp,"off")){g_autopatch=FALSE;ctl_reply(fd,"OK autopatch=0\n");}
        else ctl_reply(fd,"autopatch=%d done=%d\n",(int)g_autopatch,(int)g_autopatch_done);
        return;
    }
    if(!strcmp(line,"spam")){
        int on=(sp&&!strcmp(sp,"on"));
        if(on)spam_start();else spam_stop();
        ctl_reply(fd,"OK spam=%d\n",on);return;
    }
    if(!strcmp(line,"seq")){
        ctl_reply(fd,"seq: %s | %d/%d items\n",
            g_seq_msg[0]?g_seq_msg:"idle",
            g_seq?(int)g_seq->len:0,g_seq?(int)g_seq->len:0);return;
    }
    if(!strcmp(line,"sendtcp")){
        if(!g_tcp||!g_tcp->alive){ctl_reply(fd,"ERR no tcp shell\n");return;}
        char b[4096];snprintf(b,sizeof b,"%s\n",sp); /* bindshell :2323 needs LF, not CR */
        conn_send(g_tcp,b);ctl_reply(fd,"OK\n");return;
    }
    if(!strcmp(line,"tcpshell")){
        /* tcpshell [host] [port|off] — open/close the TCP shell link.
         * Headless-safe (no VTE): RX accumulates in the TCP ring,
         * read it back with tcrecv/tctail. */
        if(sp&&!strcmp(sp,"off")){conn_close(g_tcp);g_tcp=NULL;ctl_reply(fd,"OK tcp closed\n");return;}
        conn_close(g_tcp);g_tcp=NULL;
        char h[256]={0};int port=2323;
        if(sp&&*sp){
            char*e=sp;while(*e&&*e!=' '&&*e!='\t')e++;
            size_t hl=(size_t)(e-sp);if(hl>=sizeof h)hl=sizeof h-1;
            memcpy(h,sp,hl);h[hl]=0;
            while(*e==' '||*e=='\t')e++;
            if(*e)port=atoi(e);
        }
        g_tcp=conn_new_tcp(*h?h:TV_IP,port,NULL,NULL);
        if(g_tcp){snprintf(g_tcp_host,sizeof g_tcp_host,"%s",*h?h:TV_IP);g_tcp_port=port;}
        ctl_reply(fd,g_tcp?"OK tcp open %s:%d\n":"ERR tcp connect failed %s:%d\n",
            *h?h:TV_IP,port);return;
    }
    if(!strcmp(line,"tcrecv")){
        if(g_tcp_len)send(fd,g_tcp_buf,g_tcp_len,MSG_NOSIGNAL);
        ctl_reply(fd,"\n<<<EOF>>>\n");return;
    }
    if(!strcmp(line,"tctail")){
        long n=sp&&*sp?strtol(sp,NULL,0):4096;
        if(n<0)n=0;if((size_t)n>g_tcp_len)n=g_tcp_len;
        if(n)send(fd,g_tcp_buf+g_tcp_len-n,n,MSG_NOSIGNAL);
        ctl_reply(fd,"\n<<<EOF>>>\n");return;
    }
    if(!strcmp(line,"dif")){
        ctl_reply(fd,"diff: %s\n",g_dif_msg[0]?g_dif_msg:"idle");return;
    }
    if(!strcmp(line,"expect")&&sp){
        /* expect <pattern> [timeout_s] — async: replies FOUND/TIMEOUT when UART shows it */
        char*sp2=sp;while(*sp2&&*sp2!=' '&&*sp2!='\t')sp2++;
        double tmo=20.0;
        if(*sp2){*sp2=0;sp2++;while(*sp2==' '||*sp2=='\t')sp2++;
            if(*sp2)tmo=strtod(sp2,NULL);}
        if(!*sp){ctl_reply(fd,"ERR usage: expect <pattern> [timeout_s]\n");return;}
        expect_add(fd,sp,tmo);return; /* reply comes async */
    }
    if(!strcmp(line,"qseq")&&sp){
        /* qseq <cmd1>;<cmd2>;... — queue literal U-Boot cmds then run */
        if(seq_busy()){ctl_reply(fd,"ERR seq busy\n");return;}
        seq_clear();
        int n=0;char*p=sp;
        while(*p){
            char*e=strchr(p,';');if(e)*e=0;
            while(*p==' '||*p=='\t')p++;
            char*e2=p+strlen(p);while(e2>p&&(e2[-1]==' '||e2[-1]=='\t'||e2[-1]=='\r'||e2[-1]=='\n'))*--e2=0;
            if(*p){seq_add(p,1,0);n++;}
            if(!e)break;p=e+1;
        }
        if(!n){ctl_reply(fd,"ERR empty qseq\n");return;}
        seq_start();ctl_reply(fd,"OK qseq %d cmds\n",n);return;
    }
    if(!strcmp(line,"fullboot")){
        if(seq_busy()){ctl_reply(fd,"ERR seq busy\n");return;}
        queue_fullboot_seq();seq_start();
        ctl_reply(fd,"OK fullboot queued\n");return;
    }
    if(!strcmp(line,"bootoad")){
        if(seq_busy()){ctl_reply(fd,"ERR seq busy\n");return;}
        /* bootoad [img] [bootargs...] — img defaults /KL_pristine.bin (the only
           proven kernel); everything after img = optional setenv bootargs */
        char ib[256]={0},bb[1024]={0};
        const char*p=sp?sp:"";
        while(*p==' '||*p=='\t')p++;
        const char*e=p;while(*e&&*e!=' '&&*e!='\t')e++;
        size_t il=(size_t)(e-p);if(il>=sizeof ib)il=sizeof ib-1;
        memcpy(ib,p,il);ib[il]=0;
        while(*e==' '||*e=='\t')e++;
        snprintf(bb,sizeof bb,"%s",e);
        const char*img=*ib?ib:"/KL_pristine.bin";
        queue_boot_oad(img,"",*bb?bb:"");seq_start();
        ctl_reply(fd,"OK bootoad queued: %s%s%s\n",img,*bb?" ba=":"",*bb?bb:"");return;
    }
    if(!strcmp(line,"rootfsboot")){
        /* one-click custom rootfs boot: pristine kernel + validated p21 bootargs */
        if(seq_busy()){ctl_reply(fd,"ERR seq busy\n");return;}
        queue_boot_oad("/KL_pristine.bin","",OAD_ROOTFS_BA);seq_start();
        ctl_reply(fd,"OK rootfsboot queued (custom rootfs on p21)\n");return;
    }
    if(!strcmp(line,"uart")){
        /* uart [dev|off] — open/close the UART link from the CLI.
         * No arg = auto-scan /dev/ttyUSB*|ttyACM*. Works in GUI mode too:
         * output is mirrored to the Console UART tab when present. */
        if(sp&&!strcmp(sp,"off")){
            conn_close(g_uart);g_uart=NULL;
            if(g_uart_status)gtk_label_set_text(GTK_LABEL(g_uart_status),"offline");
            ctl_reply(fd,"OK uart closed\n");return;
        }
        if(g_uart&&g_uart->alive){ctl_reply(fd,"OK uart already open\n");return;}
        conn_close(g_uart);g_uart=NULL;
        char*dev=(sp&&*sp)?g_strdup(sp):find_uart_dev();
        VteTerminal*t=g_uart_term?term_of(g_uart_term):NULL;
        g_uart=conn_new_uart(dev,t,g_uart_status);
        g_free(dev);
        if(g_uart_status)gtk_label_set_text(GTK_LABEL(g_uart_status),g_uart?"uart open":"open failed");
        ctl_reply(fd,g_uart?"OK uart open\n":"ERR uart open failed\n");return;
    }
    if(!strcmp(line,"sh")&&sp){
        /* sh <cmd> — one-shot SSH exec on the TV (stock .201 or custom .154).
         * Forked child writes output to /tmp/tvtool_sh.out + .done marker;
         * tvctl.py polls the marker and prints the file. Never blocks GTK. */
        const char*home=getenv("HOME");char key[512];
        snprintf(key,sizeof key,"%s/.ssh/tv_chiq_key",home?home:"/root");
        pid_t pid=fork();
        if(pid==0){
            static const char*ips[]={"<DEVICE_IP>",NULL};
            for(int i=0;ips[i];i++){
                if(!tcp_probe22(ips[i]))continue;
                char cmd[9000];
                snprintf(cmd,sizeof cmd,
                    "timeout 20 ssh -i \"%s\" -o StrictHostKeyChecking=no "
                    "-o ConnectTimeout=4 -o ConnectionAttempts=1 -o BatchMode=yes "
                    "-o UserKnownHostsFile=/dev/null "
                    "root@%s '%s' > /tmp/tvtool_sh.out 2>&1",
                    key,ips[i],sp);
                int st=system(cmd);
                if(st==0)break; /* ssh succeeded — stop at first working host */
            }
            int m=open("/tmp/tvtool_sh.done",O_WRONLY|O_CREAT|O_TRUNC,0644);
            if(m>=0)close(m);
            _exit(0);
        }
        ctl_reply(fd,pid>0?"OK sh launched (result -> /tmp/tvtool_sh.out)\n":"ERR fork failed\n");
        return;
    }
    if(!strcmp(line,"quit")){
        /* clean GUI exit from the CLI */
        ctl_reply(fd,"OK quitting\n");
        g_idle_add((GSourceFunc)gtk_main_quit,NULL);
        return;
    }
    if(!strcmp(line,"restartgui")){
        /* respawn this same binary after we exit (singleton lock releases
         * on exit, child starts ~1s later and takes it) */
        char exe[512];self_exe(exe,sizeof exe);
        if(!*exe){ctl_reply(fd,"ERR cannot resolve exe path\n");return;}
        pid_t pid=fork();
        if(pid==0){
            /* retry until the singleton lock is free (parent still exiting) */
            execlp("sh","sh","-c",
                "i=0; while [ $i -lt 15 ]; do sleep 1; DISPLAY=${DISPLAY:-:0} \"$1\" && break; i=$((i+1)); done",
                "tvtool-restart",exe,(char*)NULL);
            _exit(1);
        }
        ctl_reply(fd,pid>0?"OK restartgui (relaunching %s)\n":"ERR fork failed\n",exe);
        g_idle_add((GSourceFunc)gtk_main_quit,NULL);
        return;
    }
    if(!strcmp(line,"poweroff")){
        /* TV poweroff via SSH one-shot (cold boot on next power-on —
         * avoids the warm-reboot MBOOT panel hazard entirely) */
        const char*how=poweroff_tv();
        ctl_reply(fd,how?"OK poweroff via %s\n":"ERR no channel\n",how?how:"");
        return;
    }
    if(!strcmp(line,"help")){
        ctl_reply(fd,"cmds: ping status uart [dev|off] seq dif send <cmd> tcpshell [host] [port|off] sendtcp <cmd> tcrecv tctail [n] raw <bytes> recv tail [n] dump <path> expect <pat> [tmo] patch autopatch on|off spam on|off flash <part> <path> reboot poweroff quit restartgui sh <cmd> qseq <c1>;<c2>;... fullboot bootoad [img] [bootargs...] rootfsboot gocustom gostock help\n");return;
    }
    if(!strcmp(line,"flash")&&sp){
        /* flash <part> <abspath> — chunked TFTP flash via preset engine */
        char*sp2=sp;while(*sp2&&*sp2!=' '&&*sp2!='\t')sp2++;
        if(*sp2){*sp2=0;sp2++;while(*sp2==' '||*sp2=='\t')sp2++;}
        if(!*sp||!*sp2){ctl_reply(fd,"ERR usage: flash <part> <abspath>\n");return;}
        preset_flash_abs(sp2,sp);
        ctl_reply(fd,"OK flash queued: %s -> %s\n",sp2,sp);return;
    }
    if(!strcmp(line,"reboot")){
        const char*how=reboot_tv();
        ctl_reply(fd,how?"OK reboot via %s\n":"ERR no channel\n",how?how:"");return;
    }
    if(!strcmp(line,"gocustom")){
        /* stock->custom: reboot, catch U-Boot prompt, auto-run custom rootfs boot */
        if(!g_uart||!g_uart->alive){ctl_reply(fd,"ERR no uart\n");return;}
        if(g_mboot_loop>=3){ctl_reply(fd,"ERR MBOOT loop active - cold power-cycle the TV first, then retry\n");return;}
        g_go_custom=TRUE;g_autopatch_done=FALSE;
        spam_start(); /* arm \r spam so the U-Boot prompt is caught */
        const char*how=reboot_tv();
        ctl_reply(fd,"OK gocustom armed (reboot %s) — custom rootfs boots on U-Boot prompt\n",
                  how?how:"pending/no channel");return;
    }
    if(!strcmp(line,"gostock")||!strcmp(line,"stock")){
        /* custom->stock: reboot, catch U-Boot prompt, run stock fullboot seq.
           Plain reboot alone can stall in the MBOOT panel loop, so we do the
           same prompt-catch dance as gocustom but queue 'fullboot' instead. */
        if(!g_uart||!g_uart->alive){ctl_reply(fd,"ERR no uart\n");return;}
        if(g_mboot_loop>=3){ctl_reply(fd,"ERR MBOOT loop active - cold power-cycle the TV first, then retry\n");return;}
        g_go_stock=TRUE;g_autopatch_done=FALSE;
        spam_start();
        const char*how=reboot_tv();
        ctl_reply(fd,"OK gostock armed (reboot %s) — stock fullboot on U-Boot prompt\n",
                  how?how:"pending/no channel");return;
    }
    ctl_reply(fd,"ERR unknown cmd (try help)\n");
}

typedef struct CtlCli { GIOChannel*ch; gchar*buf; gsize len,cap; } CtlCli;

static void ctl_cli_free(CtlCli*c){
    if(!c)return;
    if(c->ch)g_io_channel_unref(c->ch);
    g_free(c->buf);g_free(c);
}
static gboolean ctl_cli_io(GIOChannel*ch,GIOCondition cond,gpointer data){
    CtlCli*c=data;(void)ch;
    int cfd=g_io_channel_unix_get_fd(ch);
    gchar tmp[8192];ssize_t n=recv(cfd,tmp,sizeof tmp,0);
    if(n>0){
        if(c->len+n+1>c->cap){c->cap=(c->len+n+1)*2;c->buf=g_renew(gchar,c->buf,c->cap);}
        memcpy(c->buf+c->len,tmp,n);c->len+=n;c->buf[c->len]=0;
        char*p=c->buf;char*nl;
        while((nl=memchr(p,'\n',c->len-(p-c->buf)))){
            *nl=0;ctl_do(cfd,p);
            p=nl+1;
        }
        size_t rem=c->len-(p-c->buf);
        if(rem){memmove(c->buf,p,rem);c->len=rem;c->buf[c->len]=0;}
        else c->len=0;
        return G_SOURCE_CONTINUE;
    }
    if(n==0||(cond&(G_IO_HUP|G_IO_ERR|G_IO_NVAL))){ctl_cli_free(c);return G_SOURCE_REMOVE;}
    return G_SOURCE_CONTINUE; /* EAGAIN */
}
static gboolean ctl_accept(GIOChannel*ch,GIOCondition cond,gpointer data){
    (void)data;
    int fd=g_io_channel_unix_get_fd(ch);
    struct sockaddr_un a;socklen_t al=sizeof a;
    int c=accept(fd,(void*)&a,&al);if(c<0)return G_SOURCE_CONTINUE;
    GIOChannel*cc=g_io_channel_unix_new(c);
    g_io_channel_set_encoding(cc,NULL,NULL);
    CtlCli*cli=g_new0(CtlCli,1);cli->ch=cc;cli->cap=8192;cli->buf=g_new0(gchar,cli->cap);
    g_io_add_watch(cc,G_IO_IN|G_IO_HUP|G_IO_ERR,ctl_cli_io,cli);
    return G_SOURCE_CONTINUE;
}
static void ctl_server_start(void){
    unlink(CTL_SOCK);
    g_ctl_fd=socket(AF_UNIX,SOCK_STREAM,0);
    if(g_ctl_fd<0)return;
    struct sockaddr_un a={0};a.sun_family=AF_UNIX;strncpy(a.sun_path,CTL_SOCK,sizeof a.sun_path-1);
    if(bind(g_ctl_fd,(void*)&a,sizeof a)<0||listen(g_ctl_fd,8)<0){close(g_ctl_fd);g_ctl_fd=-1;return;}
    chmod(CTL_SOCK,0666);
    GIOChannel*ch=g_io_channel_unix_new(g_ctl_fd);
    g_io_add_watch(ch,G_IO_IN,ctl_accept,NULL);
}

/* =================== minimal WebSocket client =================== */
typedef struct Ws {
    int fd; GIOChannel *chan; guint watch;
    GtkWidget *out,*status;
    unsigned char *rx; size_t rxlen,rxcap;
    gboolean handshake_done;
    int sn;
} Ws;
static Ws *g_ws=NULL;

static void ws_append_rx(Ws*w,const void*p,size_t n){
    if(w->rxlen+n>w->rxcap){w->rxcap=(w->rxlen+n)*2+1024;w->rx=realloc(w->rx,w->rxcap);}
    memcpy(w->rx+w->rxlen,p,n);w->rxlen+=n;
}
static void ws_out_text(Ws*w,const char*s,size_t n){
    if(!w->out)return;
    GtkTextBuffer*b=gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->out));
    GtkTextIter it;gtk_text_buffer_get_end_iter(b,&it);
    gchar*t=g_strndup((char*)s,n);
    gtk_text_buffer_insert(b,&it,t,-1);g_free(t);
}
static void ws_parse(Ws*w){
    for(;;){
        if(w->rxlen<2)break;
        int opcode=0;
        /* need full frame: replicate len calc */
        size_t len=w->rx[1]&0x7f,off=2;
        if(len==126){if(w->rxlen<4)break;len=(w->rx[2]<<8)|w->rx[3];off=4;}
        else if(len==127){if(w->rxlen<10)break;len=0;for(int i=0;i<8;i++)len=(len<<8)|w->rx[2+i];off=10;}
        int masked=w->rx[1]&0x80; if(masked)off+=4;
        if(w->rxlen<off+len)break;
        const unsigned char*pay=w->rx+off;
        if(opcode==1||opcode==0){ /* text or continuation */
            if(masked){static unsigned char mk[4];memcpy(mk,w->rx+off-4,4);for(size_t i=0;i<len;i++)((unsigned char*)pay)[i]^=mk[i%4];}
            ws_out_text(w,(char*)pay,len);
            log_raw("ws-rx",(char*)pay,len>400?400:len);
        } else if(opcode==9){ /* ping -> pong */
            unsigned char hdr[4]={0x8A,0x80,0,0};
            /* minimal: send pong unmasked? client must mask; send masked empty-ish */
            (void)hdr;
        } else if(opcode==8){ /* close */
            gtk_label_set_text(GTK_LABEL(w->status),"ws closed");
        }
        memmove(w->rx,w->rx+off+len,w->rxlen-off-len);w->rxlen-=off+len;
    }
}
static void ws_send_text(Ws*w,const char*s){
    size_t n=strlen(s);
    unsigned char hdr[14];size_t ho=0;
    hdr[ho++]=0x81; /* FIN+text */
    if(n<126){hdr[ho++]=0x80|(unsigned char)n;}
    else if(n<65536){hdr[ho++]=0x80|126;hdr[ho++]=n>>8;hdr[ho++]=n&0xff;}
    else{hdr[ho++]=0x80|127;for(int i=7;i>=0;i--)hdr[ho++]=(n>>(8*i))&0xff;}
    unsigned char mk[4]={0x12,0x34,0x56,0x78};memcpy(hdr+ho,mk,4);ho+=4;
    g_io_channel_write_chars(w->chan,(char*)hdr,ho,NULL,NULL);
    for(size_t i=0;i<n;i++){unsigned char ch=s[i]^mk[i%4];g_io_channel_write_chars(w->chan,(char*)&ch,1,NULL,NULL);}
    g_io_channel_flush(w->chan,NULL);
    log_raw("ws-tx",s,n>400?400:n);
}
static void ws_handshake_done(Ws*w){
    w->handshake_done=TRUE;
    gtk_label_set_text(GTK_LABEL(w->status),"ws open");
    /* register session owner */
    char msg[128];snprintf(msg,sizeof msg,"{\"sn\":%d,\"name\":\"RegisterSessionOwner\",\"args\":{\"url\":\"file:///index.html\"}}",w->sn++);
    ws_send_text(w,msg);
}
static int ws_b64key(char*out){
    static const char*t="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned char b[16];for(int i=0;i<16;i++)b[i]=rand()&0xff;
    int o=0;for(int i=0;i<16;i+=3){int v=(b[i]<<16)|((i+1<16?b[i+1]:0)<<8)|(i+2<16?b[i+2]:0);out[o++]=t[v>>18&63];out[o++]=t[v>>12&63];out[o++]=i+1<16?t[v>>6&63]:'=';out[o++]=i+2<16?t[v&63]:'=';}
    out[o]=0;return o;
}
static gboolean ws_io(GIOChannel*ch,GIOCondition cond,gpointer data){
    Ws*w=data;
    if(cond&G_IO_IN){
        gchar buf[65536];gsize n=0;
        GIOStatus st=g_io_channel_read_chars(ch,buf,sizeof buf,&n,NULL);
        if(st==G_IO_STATUS_NORMAL&&n>0){
            ws_append_rx(w,buf,n);
            if(!w->handshake_done){
                /* look for end of HTTP headers */
                char*e=strstr((char*)w->rx,"\r\n\r\n");
                if(e){
                    /* check 101 */
                    if(strstr((char*)w->rx,"101")) ws_handshake_done(w);
                    else gtk_label_set_text(GTK_LABEL(w->status),"ws handshake failed");
                    size_t used=(e+4)-(char*)w->rx;
                    memmove(w->rx,w->rx+used,w->rxlen-used);w->rxlen-=used;
                }
            } else ws_parse(w);
        } else if(st!=G_IO_STATUS_AGAIN){
            gtk_label_set_text(GTK_LABEL(w->status),"closed");return G_SOURCE_REMOVE;
        }
        return G_SOURCE_CONTINUE;
    }
    if(cond&(G_IO_HUP|G_IO_ERR|G_IO_NVAL)){gtk_label_set_text(GTK_LABEL(w->status),"closed");return G_SOURCE_REMOVE;}
    return G_SOURCE_CONTINUE;
}
static Ws *ws_connect(const char*host,int port,GtkWidget*out,GtkWidget*st){
    int fd=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(port);
    if(inet_pton(AF_INET,host,&a.sin_addr)<1){close(fd);return NULL;}
    if(connect(fd,(void*)&a,sizeof a)<0){close(fd);return NULL;}
    Ws*w=g_new0(Ws,1);w->fd=fd;w->out=out;w->status=st;w->sn=0;w->rxcap=8192;w->rx=malloc(w->rxcap);
    char key[32];ws_b64key(key);
    char req[1024];int rn=snprintf(req,sizeof req,
        "GET / HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Protocol: mstar-webui-c2s\r\n\r\n",host,port,key);
    if(write(fd,req,rn)<0){close(fd);g_free(w->rx);g_free(w);return NULL;}
    w->chan=g_io_channel_unix_new(fd);
    g_io_channel_set_encoding(w->chan,NULL,NULL);
    w->watch=g_io_add_watch(w->chan,G_IO_IN|G_IO_HUP|G_IO_ERR,ws_io,w);
    gtk_label_set_text(GTK_LABEL(st),"handshake...");
    return w;
}
static void ws_api(Ws*w,const char*name,const char*args){
    if(!w)return;
    char msg[2048];
    snprintf(msg,sizeof msg,"{\"sn\":%d,\"name\":\"%s\",\"args\":%s}",w->sn++,name,args?args:"{}");
    ws_send_text(w,msg);
}

/* =================== UI =================== */
static Conn *g_uart=NULL,*g_tcp=NULL;
static GtkWidget *g_uart_term,*g_tcp_term,*g_uart_status,*g_tcp_status;
static GtkWidget *g_ws_status;
static GtkWidget *g_dev_combo,*g_host_entry,*g_port_entry,*g_cmd_entry,*g_app_entry,*g_uir_entry,*g_ws_out;
static GtkWidget *g_ssh_host,*g_ssh_port,*g_ssh_user,*g_ssh_key,*g_ssh_pass,*g_ssh_status;
static GtkWidget *g_vpaned=NULL;
static GPid g_ssh_pid=-1;

static VteTerminal* term_of(GtkWidget*w){return VTE_TERMINAL(gtk_bin_get_child(GTK_BIN(w)));}

/* first available UART adapter, or /dev/ttyUSB0 fallback */
static char *find_uart_dev(void){
    const char*pats[]={"/dev/ttyUSB[0-9]","/dev/ttyACM[0-9]",NULL};
    for(int i=0;pats[i];i++){
        glob_t g={0};
        if(glob(pats[i],0,NULL,&g)==0&&g.gl_pathc>0){char*r=g_strdup(g.gl_pathv[0]);globfree(&g);return r;}
        globfree(&g);
    }
    return g_strdup("/dev/ttyUSB0");
}

static GtkWidget *g_ssh_term; /* fwd: real def in SSH section */
static void send_to_active(const char*s){
    if(g_ssh_pid>0&&g_ssh_term){ /* interactive ssh session -> write to pty */
        VtePty*pty=vte_terminal_get_pty(term_of(g_ssh_term));
        int fd=pty?vte_pty_get_fd(pty):-1;
        if(fd>=0){if(write(fd,s,strlen(s))<0){}return;}
    }
    if(g_tcp&&g_tcp->alive){conn_send(g_tcp,s);return;}
    if(g_uart&&g_uart->alive){conn_send(g_uart,s);return;}
    if(g_uart_term)vte_terminal_feed(term_of(g_uart_term),"*** no link ***\r\n",19);
}
static void send_lines(char**lines,int n){
    for(int i=0;i<n;i++){char b[1024];snprintf(b,sizeof b,"%s\r",lines[i]);send_to_active(b);g_usleep(120000);}
}
static gboolean on_term_key(GtkWidget*w,GdkEventKey*e,gpointer d);
static GtkWidget*mk_term(){
    VteTerminal*t=VTE_TERMINAL(vte_terminal_new());
    vte_terminal_set_scrollback_lines(t,10000);
    g_signal_connect(GTK_WIDGET(t),"key-press-event",G_CALLBACK(on_term_key),NULL);
    GtkWidget*sw=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(sw),GTK_WIDGET(t));return sw;
}
/* button with optional icon + label + tooltip */
static GtkWidget*btn2(const char*icon,const char*label,const char*tip,GCallback cb,gpointer data){
    GtkWidget*b=gtk_button_new();
    GtkWidget*h=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);
    gtk_container_set_border_width(GTK_CONTAINER(h),3);
    if(icon&&*icon&&gtk_icon_theme_has_icon(gtk_icon_theme_get_default(),icon)){
        GtkWidget*im=gtk_image_new_from_icon_name(icon,GTK_ICON_SIZE_BUTTON);
        gtk_box_pack_start(GTK_BOX(h),im,FALSE,FALSE,0);
    }
    GtkWidget*l=gtk_label_new(label);gtk_box_pack_start(GTK_BOX(h),l,FALSE,FALSE,0);
    gtk_container_add(GTK_CONTAINER(b),h);
    if(tip)gtk_widget_set_tooltip_text(b,tip);
    if(cb)g_signal_connect(b,"clicked",cb,data);
    return b;
}
static const char*icon_for_cmd(const char*c){
    if(!strcmp(c,"estart"))return "media-playback-start";
    if(!strcmp(c,"printenv"))return "utilities-system-monitor";
    if(!strcmp(c,"saveenv"))return "document-save";
    if(!strcmp(c,"reset"))return "system-reboot";
    if(!strcmp(c,"nstar"))return "system-software-update";
    if(!strcmp(c,"version"))return "help-about";
    if(!strncmp(c,"dumpSignature",13))return "document-properties";
    if(!strncmp(c,"mmc part",8))return "drive-harddisk";
    if(!strncmp(c,"mmc crcall",10))return "drive-harddisk";
    if(!strncmp(c,"authenticate",12))return "security-high";
    if(!strncmp(c,"setenv partial",14))return "view-list";
    if(!strncmp(c,"mmc slcrelwrchk",15))return "drive-harddisk";
    if(!strncmp(c,"dbtable",7))return "video-display";
    return NULL;
}
static void on_uart_commit(VteTerminal*t,gchar*s,guint n,gpointer d){if(g_uart)conn_send(g_uart,s);}
static GtkWidget *g_ssh_term; /* fwd: defined later as =NULL */
static gboolean on_term_key(GtkWidget*w,GdkEventKey*e,gpointer d){
    (void)d;
    if(!(e->state&GDK_CONTROL_MASK)||!(e->state&GDK_SHIFT_MASK))return FALSE;
    VteTerminal*t=VTE_TERMINAL(w);
    if(e->keyval=='c'||e->keyval=='C'){
        if(vte_terminal_get_has_selection(t)){
            vte_terminal_copy_clipboard_format(t,VTE_FORMAT_TEXT);
            return TRUE;
        }
        return FALSE;
    }
    if(e->keyval=='v'||e->keyval=='V'){
        if(g_ssh_term&&w==GTK_WIDGET(term_of(g_ssh_term))){
            vte_terminal_paste_clipboard(t);return TRUE;
        }
        GtkClipboard*cb=gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        gchar*txt=gtk_clipboard_wait_for_text(cb);
        if(txt){
            if(g_uart_term&&w==GTK_WIDGET(term_of(g_uart_term))&&g_uart&&g_uart->alive)conn_send(g_uart,txt);
            else if(g_tcp_term&&w==GTK_WIDGET(term_of(g_tcp_term))&&g_tcp&&g_tcp->alive)conn_send(g_tcp,txt);
            else{g_free(txt);return FALSE;}
            g_free(txt);return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}
static void on_port_preset(GtkButton*b,gpointer d){
    (void)b;(void)d;
    const char*p=g_object_get_data(G_OBJECT(b),"port");
    if(p&&g_port_entry)gtk_entry_set_text(GTK_ENTRY(g_port_entry),p);
}
static void on_tcp_commit(VteTerminal*t,gchar*s,guint n,gpointer d){
    (void)t;(void)d;
    if(!g_tcp)return;
    /* TCP shells (bindshell :2323 etc.) are LF-based but VTE Enter emits
     * CR — translate so Enter actually submits the line */
    gchar*b=g_malloc(n+1);
    for(guint i=0;i<n;i++)b[i]=(s[i]=='\r')?'\n':s[i];
    b[n]=0;
    conn_send(g_tcp,b);g_free(b);
}
static void on_clear_term(GtkButton*b,gpointer d){
    GtkWidget*w=g_object_get_data(G_OBJECT(b),"term");
    if(w)vte_terminal_reset(term_of(w),FALSE,TRUE);
}
static void on_send_bytes(GtkButton*b,gpointer d){
    (void)d;
    const char*s=g_object_get_data(G_OBJECT(b),"bytes");
    if(g_uart&&g_uart->alive&&s)conn_send(g_uart,s);
}
static GtkWidget *g_nb=NULL,*g_cnb=NULL;
static gboolean on_key_press(GtkWidget*w,GdkEventKey*e,gpointer d){
    (void)w;(void)d;
    if((e->state&GDK_CONTROL_MASK)&&e->keyval>=GDK_KEY_1&&e->keyval<=GDK_KEY_3){
        int i=e->keyval-GDK_KEY_1;
        if(e->state&GDK_SHIFT_MASK){if(g_cnb)gtk_notebook_set_current_page(GTK_NOTEBOOK(g_cnb),i);}
        else if(g_nb)gtk_notebook_set_current_page(GTK_NOTEBOOK(g_nb),i);
        return TRUE;
    }
    return FALSE;
}
static gboolean tab_apply_idle(gpointer p){
    char*tab=(char*)p;
    struct{const char*n;int o,i;}tabs[]={{"uart",0,0},{"ssh",0,1},{"shell",0,2},{"webui",1,-1},{"presets",2,-1},{"parts",3,-1},{NULL,0,0}};
    for(int i=0;tabs[i].n;i++)if(tab&&*tab&&!strcmp(tab,tabs[i].n)){
        gtk_notebook_set_current_page(GTK_NOTEBOOK(g_nb),tabs[i].o);
        if(tabs[i].i>=0)gtk_notebook_set_current_page(GTK_NOTEBOOK(g_cnb),tabs[i].i);
        break;
    }
    g_free(tab);
    return G_SOURCE_REMOVE;
}
static int g_vpaned_pos=-1; /* saved splitter position */
static gboolean vpaned_init_pos(gpointer _){
    GtkAllocation a;gtk_widget_get_allocation(g_vpaned,&a);
    if(a.height<=120)return G_SOURCE_CONTINUE; /* retry until allocated */
    if(g_vpaned_pos>0)gtk_paned_set_position(GTK_PANED(g_vpaned),g_vpaned_pos);
    else gtk_paned_set_position(GTK_PANED(g_vpaned),(int)(a.height*0.68));
    return G_SOURCE_REMOVE;
}

/* ---- window geometry persistence (~/.config/tvtool/geometry) ---- */
static void geom_save(GtkWidget*w){
    const char*d=g_get_user_config_dir();
    char dir[600],path[700];
    snprintf(dir,sizeof dir,"%s/tvtool",d?d:"");
    g_mkdir_with_parents(dir,0755);
    snprintf(path,sizeof path,"%s/geometry",dir);
    int x=0,y=0,ww=0,hh=0;gtk_window_get_position(GTK_WINDOW(w),&x,&y);
    gtk_window_get_size(GTK_WINDOW(w),&ww,&hh);
    if(g_vpaned)g_vpaned_pos=gtk_paned_get_position(GTK_PANED(g_vpaned));
    FILE*f=fopen(path,"w");if(f){fprintf(f,"%d %d %d %d %d\n",x,y,ww,hh,g_vpaned_pos);fclose(f);}
}
static void geom_restore(GtkWidget*w){
    const char*d=g_get_user_config_dir();
    char path[700];snprintf(path,sizeof path,"%s/tvtool/geometry",d?d:"");
    FILE*f=fopen(path,"r");if(!f)return;
    int x,y,wd,ht,pp=-1;
    if(fscanf(f,"%d %d %d %d %d",&x,&y,&wd,&ht,&pp)>=4){
        gtk_window_move(GTK_WINDOW(w),x,y);gtk_window_resize(GTK_WINDOW(w),wd,ht);
        if(pp>0)g_vpaned_pos=pp;
    }
    fclose(f);
}

static char *uart_dev_current(void){
    if(!g_dev_combo)return find_uart_dev();
    char*t=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(g_dev_combo));
    if(t&&*t)return t;
    g_free(t);return find_uart_dev();
}
static void on_uart_connect(GtkButton*b,gpointer d){
    conn_close(g_uart);g_uart=NULL;
    char*dev=uart_dev_current();
    g_uart=conn_new_uart(dev,term_of(g_uart_term),g_uart_status);
    gtk_label_set_text(GTK_LABEL(g_uart_status),g_uart?"uart open":"open failed");
    if(g_uart)vte_terminal_feed(term_of(g_uart_term),"*** uart ***\r\n",12);
    g_free(dev);
}
static void on_tcp_connect(GtkButton*b,gpointer d){
    conn_close(g_tcp);g_tcp=NULL;
    const char*host=gtk_entry_get_text(GTK_ENTRY(g_host_entry));
    int port=atoi(gtk_entry_get_text(GTK_ENTRY(g_port_entry)));
    snprintf(g_tcp_host,sizeof g_tcp_host,"%s",host?host:"");
    g_tcp_port=port?port:2323;
    g_tcp=conn_new_tcp(host,port?port:2323,term_of(g_tcp_term),g_tcp_status);
    gtk_label_set_text(GTK_LABEL(g_tcp_status),g_tcp?"tcp open":"connect failed");
    if(g_tcp)vte_terminal_feed(term_of(g_tcp_term),"*** shell ***\r\n",12);
}
/* auto-reconnect: one attempt every 10s while the checkbox is on */
static gboolean tcp_reconnect_try(gpointer _){
    (void)_;
    if(!g_tcp_auto||!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(g_tcp_auto)))return G_SOURCE_REMOVE;
    if(g_tcp&&g_tcp->alive)return G_SOURCE_REMOVE;
    if(!g_tcp_host[0]||!g_tcp_term)return G_SOURCE_REMOVE;
    conn_close(g_tcp);g_tcp=NULL;
    g_tcp=conn_new_tcp(g_tcp_host,g_tcp_port,term_of(g_tcp_term),g_tcp_status);
    if(g_tcp){
        gtk_label_set_text(GTK_LABEL(g_tcp_status),"tcp open");
        vte_terminal_feed(term_of(g_tcp_term),"*** shell (auto) ***\r\n",21);
        return G_SOURCE_REMOVE;
    }
    gtk_label_set_text(GTK_LABEL(g_tcp_status),"reconnecting...");
    return g_timeout_add_seconds(10,tcp_reconnect_try,NULL);
}

/* UART auto-reconnect: USB-serial adapters re-enumerate (ttyUSB0 -> ttyUSB1
 * etc.) — re-scan /dev/ttyUSB*|ttyACM* every 5s while the link is dead. */
static gboolean uart_reconnect_try(gpointer _){
    (void)_;
    if(g_uart&&g_uart->alive)return G_SOURCE_REMOVE;
    char*dev=uart_dev_current();
    VteTerminal*t=g_uart_term?term_of(g_uart_term):NULL;
    Conn*c=conn_new_uart(dev,t,g_uart_status);
    if(!c){ /* preferred dev gone (re-enumerated?) — rescan for any adapter */
        g_free(dev);dev=find_uart_dev();
        c=conn_new_uart(dev,t,g_uart_status);
    }
    g_free(dev);
    if(c){
        conn_close(g_uart);g_uart=c;
        if(g_uart_status)gtk_label_set_text(GTK_LABEL(g_uart_status),"uart open");
        if(t)vte_terminal_feed(t,"*** uart (auto) ***\r\n",20);
        return G_SOURCE_REMOVE;
    }
    return g_timeout_add_seconds(5,uart_reconnect_try,NULL);
}

/* ---- SSH console: interactive ssh session inside VTE (dropbear :22) ---- */
static GtkWidget *g_ssh_term=NULL;
static void on_ssh_child_exited(VteTerminal*t,gint status,gpointer d);
static void ssh_spawn_cb(VteTerminal*t,GPid pid,GError*err,gpointer data){
    GtkWidget*st=data;
    if(err){
        char b[256];snprintf(b,sizeof b,"ssh failed: %s",err->message);
        if(st)gtk_label_set_text(GTK_LABEL(st),b);
        vte_terminal_feed(t,"*** ssh spawn failed ***\r\n",26);
        return;
    }
    g_ssh_pid=pid;
    if(st)gtk_label_set_text(GTK_LABEL(st),"ssh session up");
}
static void on_ssh_child_exited(VteTerminal*t,gint status,gpointer d){
    (void)t;(void)status;
    g_ssh_pid=-1;
    if(g_ssh_status)gtk_label_set_text(GTK_LABEL(g_ssh_status),"closed");
}
static void on_ssh_connect(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(g_ssh_pid>0){kill(g_ssh_pid,SIGKILL);g_ssh_pid=-1;}
    const char*host=gtk_entry_get_text(GTK_ENTRY(g_ssh_host));
    const char*port=gtk_entry_get_text(GTK_ENTRY(g_ssh_port));
    const char*user=gtk_entry_get_text(GTK_ENTRY(g_ssh_user));
    const char*key=gtk_entry_get_text(GTK_ENTRY(g_ssh_key));
    char target[300];
    snprintf(target,sizeof target,"%s@%s",(user&&*user)?user:"root",(host&&*host)?host:TV_IP);
    char*ssh_argv[]={
        "ssh","-i",(key&&*key)?(char*)key:(char*)"~/.ssh/tv_chiq_key",
        "-o","StrictHostKeyChecking=accept-new",
        "-o","UserKnownHostsFile=/home/wozt/.ssh/known_hosts",
        "-o","ConnectTimeout=8",
        "-o","PreferredAuthentications=publickey,password",
        "-o","PubkeyAuthentication=yes",
        "-p",(port&&*port)?(char*)port:(char*)"22",
        "-t",target,NULL};
    /* expand ~ in key path */
    if(ssh_argv[2][0]=='~'){
        const char*home=getenv("HOME");
        static char kb[512];
        snprintf(kb,sizeof kb,"%s/%s",home?home:"/root",ssh_argv[2]+2);
        ssh_argv[2]=kb;
    }
    char*argv[32];int ai=0;
    const char*pass=g_ssh_pass?gtk_entry_get_text(GTK_ENTRY(g_ssh_pass)):NULL;
    if(pass&&*pass){ /* wrap with sshpass -p */
        argv[ai++]="sshpass";argv[ai++]=g_strdup("-p");argv[ai++]=g_strdup(pass);
    }
    for(int i=0;ssh_argv[i];i++)argv[ai++]=ssh_argv[i];
    argv[ai]=NULL;
    vte_terminal_spawn_async(VTE_TERMINAL(gtk_bin_get_child(GTK_BIN(g_ssh_term))),
        VTE_PTY_DEFAULT,NULL,argv,NULL,G_SPAWN_DEFAULT,NULL,NULL,NULL,-1,NULL,
        ssh_spawn_cb,g_ssh_status);
    if(g_ssh_status)gtk_label_set_text(GTK_LABEL(g_ssh_status),"connecting...");
}
static void on_cmd(GtkWidget*w,gpointer d){
    const char*s=gtk_entry_get_text(GTK_ENTRY(g_cmd_entry));
    if(s&&*s){char b[2048];snprintf(b,sizeof b,"%s\r",s);send_to_active(b);gtk_entry_set_text(GTK_ENTRY(g_cmd_entry),"");}
}

/* ---- reboot TV: try SSH, then UART, then WebUI (best effort) ---- */
static GtkWidget *g_ub_status,*g_spam_btn; /* fwd: defined in U-Boot section */
/* one-shot SSH reboot: works without an interactive VTE session.
 * Probes port 22 on the known TV IPs, then runs ssh reboot -f.
 * BatchMode + ConnectTimeout keep it non-interactive and bounded. */
static int tcp_probe22(const char*ip){
    int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 0;
    struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(22);
    if(inet_pton(AF_INET,ip,&a.sin_addr)<1){close(fd);return 0;}
    fcntl(fd,F_SETFL,O_NONBLOCK);
    int rc=connect(fd,(void*)&a,sizeof a);
    if(rc<0&&errno==EINPROGRESS){
        fd_set wf;FD_ZERO(&wf);FD_SET(fd,&wf);
        struct timeval tv={1,0};
        if(select(fd+1,NULL,&wf,NULL,&tv)<=0){close(fd);return 0;}
        int e=0;socklen_t l=sizeof e;
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&l)<0)e=1;
        close(fd);return e==0;
    }
    close(fd);return rc==0;
}
/* generic one-shot SSH command on the TV (forked, timeout-guarded).
 * Returns "SSH" if a host answered :22 and the child was spawned. */
static const char *ssh_tv_cmd(const char*remote){
    static const char*ips[]={"<DEVICE_IP>",NULL};
    const char*home=getenv("HOME");char key[512];
    snprintf(key,sizeof key,"%s/.ssh/tv_chiq_key",home?home:"/root");
    char hit[2][64];int nh=0;
    for(int i=0;ips[i]&&nh<2;i++)
        if(tcp_probe22(ips[i])){snprintf(hit[nh],64,"%s",ips[i]);nh++;}
    if(!nh)return NULL;
    pid_t pid=fork();
    if(pid==0){
        for(int i=0;i<nh;i++){
            char cmd[900];
            snprintf(cmd,sizeof cmd,
                "timeout 10 ssh -i \"%s\" -o StrictHostKeyChecking=no "
                "-o ConnectTimeout=4 -o ConnectionAttempts=1 -o BatchMode=yes "
                "-o UserKnownHostsFile=/dev/null "
                "root@%s %s",key,hit[i],remote);
            system(cmd);
        }
        _exit(0);
    }
    return pid>0?"SSH":NULL;
}
static const char *ssh_reboot_once(void){
    return ssh_tv_cmd("reboot -f");
}
static const char *poweroff_tv(void){
    /* interactive SSH session first (VTE), then one-shot */
    if(g_ssh_pid>0){
        VtePty*pty=vte_terminal_get_pty(term_of(g_ssh_term));
        int fd=pty?vte_pty_get_fd(pty):-1;
        if(fd>=0){if(write(fd,"poweroff\n",9)<0){}return "SSH";}
    }
    if(g_tcp&&g_tcp->alive){conn_send(g_tcp,"poweroff\n");return "TCP";}
    if(g_uart&&g_uart->alive){conn_send(g_uart,"poweroff\n");return "UART";}
    return ssh_tv_cmd("poweroff");
}
static const char *reboot_tv(void){
    if(g_ssh_pid>0){
        VtePty*pty=vte_terminal_get_pty(term_of(g_ssh_term));
        int fd=pty?vte_pty_get_fd(pty):-1;
        if(fd>=0){if(write(fd,"reboot -f\n",10)<0){}return "SSH";}
    }
    if(g_tcp&&g_tcp->alive){conn_send(g_tcp,"reboot -f\n");return "TCP";}
    const char*sh=ssh_reboot_once();
    if(sh)return sh;
    if(g_uart&&g_uart->alive){conn_send(g_uart,"reset\n");return "UART";}
    if(g_ws){ws_api(g_ws,"OpenNativeUI","{\"command\":\"open_from_webui: poweroff\"}");return "WebUI (best effort)";}
    return NULL;
}
static void status_bar_msg(const char*fmt,...){
    char b[512];va_list ap;va_start(ap,fmt);vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
    if(g_uart_status)gtk_label_set_text(GTK_LABEL(g_uart_status),b);
}
/* ---- destructive-action confirmation dialogs ---- */
static GtkWidget *g_win=NULL;
static void confirm_resp(GtkDialog*d,gint resp,gpointer u){
    GCallback cb=(GCallback)g_object_get_data(G_OBJECT(d),"cb");
    gpointer data=g_object_get_data(G_OBJECT(d),"data");
    gtk_widget_destroy(GTK_WIDGET(d));
    if(resp==GTK_RESPONSE_OK&&cb)((void(*)(gpointer,gpointer))cb)(NULL,data);
}
static void confirm_run(const char*title,const char*msg,GCallback cb,gpointer data){
    GtkWidget*d=gtk_message_dialog_new(GTK_WINDOW(g_win),GTK_DIALOG_MODAL,
        GTK_MESSAGE_WARNING,GTK_BUTTONS_NONE,"%s",msg);
    /* explicit English labels: stock buttons follow the system locale */
    gtk_dialog_add_button(GTK_DIALOG(d),"Cancel",GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(d),"OK",GTK_RESPONSE_OK);
    gtk_window_set_title(GTK_WINDOW(d),title?title:"Confirm");
    g_object_set_data(G_OBJECT(d),"cb",cb);
    g_object_set_data(G_OBJECT(d),"data",data);
    g_signal_connect(d,"response",G_CALLBACK(confirm_resp),NULL);
    gtk_widget_show_all(d);
}
static void on_reboot_tv_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    const char*how=reboot_tv();
    status_bar_msg(how?"reboot via %s — TV restarting": "no channel: connect SSH, shell TCP, UART or WebUI first",how?how:"");
}
static void on_reboot_tv(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("Reboot TV","Reboot the TV now?\n\nOrder: SSH -> shell TCP -> UART -> WebUI (best effort).",G_CALLBACK(on_reboot_tv_exec),NULL);
}
static gboolean spam_enable_later(gpointer _){
    (void)_;
    spam_start();
    if(g_ub_status)gtk_label_set_text(GTK_LABEL(g_ub_status),"spamming \\r for U-Boot prompt...");
    return G_SOURCE_REMOVE;
}
static void on_reboot_prompt_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    const char*how=reboot_tv();
    if(!how){status_bar_msg("no channel for reboot");return;}
    status_bar_msg("reboot via %s — U-Boot prompt capture in ~10s",how);
    g_timeout_add_seconds(10,spam_enable_later,NULL);
}
/* Wake-on-LAN: magic packet broadcast — wakes the TV from standby (~15s).
 * MAC = ethaddr <MAC_ADDRESS> (tvtool is git-ignored, local only). */
static void on_wol(GtkButton*b,gpointer d){
    (void)b;(void)d;
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    if(fd<0){status_bar_msg("WoL: socket failed");return;}
    int one=1;setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof one);
    unsigned char pkt[102];memset(pkt,0xFF,6);
    unsigned char mac[6]={0x00,0x00,0x00,0x00,0x00,0x00 /* <MAC_ADDRESS> */};
    for(int i=0;i<16;i++)memcpy(pkt+6+i*6,mac,6);
    int sent=0;
    struct sockaddr_in a={0};a.sin_family=AF_INET;
    unsigned long bcast[3]={0x00000000 /* <DEVICE_IP> *//*<DEVICE_IP>*/,0xFFFFFFFF/*255.255.255.255*/,0x00000000 /* <DEVICE_IP> *//*<DEVICE_IP>*/};
    for(int t=0;t<3;t++)for(int p=0;p<2;p++){
        a.sin_port=htons(p==0?9:7);a.sin_addr.s_addr=bcast[t];
        if(sendto(fd,pkt,sizeof pkt,0,(void*)&a,sizeof a)>0)sent++;
    }
    /* directed packet to the last known TV IP too */
    for(int p=0;p<2;p++){
        a.sin_port=htons(p==0?9:7);a.sin_addr.s_addr=htonl(0x00000000 /* <DEVICE_IP> */);/*<DEVICE_IP>*/
        if(sendto(fd,pkt,sizeof pkt,0,(void*)&a,sizeof a)>0)sent++;
    }
    close(fd);
    status_bar_msg(sent?"WoL magic packet sent — TV waking (~15 s), then bindshell :2323 / sshd :22":"WoL send failed");
}
static void on_reboot_prompt(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("Reboot + U-Boot prompt","Reboot the TV then auto-capture the U-Boot prompt << MStar >># (~10s)?",G_CALLBACK(on_reboot_prompt_exec),NULL);
}
static const struct{const char*l;int di;}PANELS[]={
    {"UHG7LSS01 di10",10},{"UHG7LSS01 di14",14},{"UHG7LSS01 di17",17},{"UHG7LSS01 di8",8},
    {"UCG7LSS01 di48",48},{"UCG7LSS01 di49",49},{"UHG7NSS01 di33",33},{"UCG7NSS01 di41",41}};
static const struct{const char*l;const char*c;}PRESETS[]={
    {"id / uname","id; uname -a"},{"mounts","mount"},{"netstat","netstat -tlnp 2>/dev/null || netstat -tln"},
    {"ifconfig","ifconfig -a | head -40"},{"dmesg tail","dmesg | tail -40"},{"free/df","free; df -h"},
    {"list apps","ls /applications"},{"remount apps rw","mount -o remount,rw /applications; mount|grep app"},
    {"disable Netflix","mount -o remount,rw /applications; mv /applications/Netflix /applications/Netflix.off; sync"},
    {"restore Netflix","mount -o remount,rw /applications; mv /applications/Netflix.off /applications/Netflix; sync"},
    {"WebUI cfg","ls -la /cusdata/config/WebUIConfig/ 2>/dev/null"},{"devmem probe","devmem 0x1e000000 32; devmem 0x1e000004 32"},
    {"mire ~60fps","export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS; /Customer/dfb2_60 -t 0 -d 1 &"},
    {"mire stop","killall dfb2_60 dfb2 2>/dev/null; echo MIRE_STOPPED"},
    {"reboot","reboot"},{"poweroff","poweroff"}};
static gboolean reboot_cb(gpointer _){send_to_active("reboot\r");return G_SOURCE_REMOVE;}
static void on_panel_exec(GtkButton*b,gpointer d){
    int di=GPOINTER_TO_INT(d);
    char l1[]="mount -o remount,rw /cusdata 2>/dev/null";
    char l2[160],l3[64],l4[]="sync";
    snprintf(l2,sizeof l2,"cp /cusdata/config/dataIndex/dataIndex_%d.ini /cusdata/config/dataIndex/dataIndex_73.ini",di);
    snprintf(l3,sizeof l3,"echo PANEL_SET_%d",di);
    char*l[]={l1,l2,l3,l4};send_lines(l,4);
    g_timeout_add_seconds(2,reboot_cb,NULL);
}
static void on_panel(GtkButton*b,gpointer d){
    (void)b;
    int di=GPOINTER_TO_INT(d);
    const char*lbl=NULL;for(int i=0;i<8;i++)if(PANELS[i].di==di)lbl=PANELS[i].l;
    char m[256];snprintf(m,sizeof m,"Write dataIndex_%d.ini (%s) + REBOOT the TV?",di,lbl?lbl:"?");
    confirm_run("Change panel",m,G_CALLBACK(on_panel_exec),d);
}
static void on_preset(GtkButton*b,gpointer d){
    const char*c=g_object_get_data(G_OBJECT(b),"cmd");if(!c)return;
    char tmp[1024];strncpy(tmp,c,1023);tmp[1023]=0;
    char*sv=NULL,*tok=strtok_r(tmp,";",&sv);char*lines[16];int n=0;
    while(tok&&n<16){while(*tok==' ')tok++;char*e=tok+strlen(tok);while(e>tok&&(e[-1]==' '))*--e=0;if(*tok)lines[n++]=tok;tok=strtok_r(NULL,";",&sv);}
    send_lines(lines,n);
}
static void on_ws_connect(GtkButton*b,gpointer d){
    if(g_ws){g_source_remove(g_ws->watch);if(g_ws->chan)g_io_channel_unref(g_ws->chan);close(g_ws->fd);g_free(g_ws->rx);g_free(g_ws);g_ws=NULL;}
    const char*host=gtk_entry_get_text(GTK_ENTRY(g_host_entry));
    if(!host||!*host)host=TV_IP;
    g_ws=ws_connect(host,3697,g_ws_out,g_ws_status);
}
static void on_ws_send(GtkButton*b,gpointer d){
    const char*name=g_object_get_data(G_OBJECT(b),"name");
    const char*args=g_object_get_data(G_OBJECT(b),"args");
    ws_api(g_ws,name,args?args:"{}");
}
static void on_openapp(GtkButton*b,gpointer d){
    const char*app=gtk_entry_get_text(GTK_ENTRY(g_app_entry));if(!app||!*app)return;
    char a[512];snprintf(a,sizeof a,"{\"appName\":\"%s\",\"deepLink\":null}",app);
    ws_api(g_ws,"OpenApp",a);
}
static void on_opennative(GtkButton*b,gpointer d){
    const char*c=gtk_entry_get_text(GTK_ENTRY(g_uir_entry));if(!c||!*c)return;
    char a[1024];snprintf(a,sizeof a,"{\"command\":\"%s\"}",c);
    ws_api(g_ws,"OpenNativeUI",a);
}
static gboolean on_src_send(GtkButton*b,gpointer d){
    const char*v=gtk_entry_get_text(GTK_ENTRY(g_object_get_data(G_OBJECT(b),"entry")));
    char a[256];snprintf(a,sizeof a,"{\"inputSource\":\"%s\"}",v?v:"");
    ws_api(g_ws,"SetInputSource",a);return FALSE;
}

/* =================== U-Boot flash engine =================== */
#define UB_CHUNK 0x2000000L          /* 32 MiB TFTP chunks */
#define UB_TFTP_ADDR "0x40000000"
#define UB_TMPDIR "/tmp/chiq_tftp"

static gboolean g_ub_prompt=FALSE;
static guint g_spam_tid=0;
static GtkWidget *g_ub_status=NULL,*g_seq_status=NULL,*g_spam_btn=NULL,*g_autospam_chk=NULL;
static GtkWidget *g_part_combo=NULL,*g_img_entry=NULL,*g_tftp_entry=NULL,*g_oad_img=NULL,*g_oad_dtb=NULL,*g_oad_ba=NULL;
static GtkWidget *g_srvip=NULL,*g_ipaddr=NULL,*g_netmask=NULL;

/* ---- persist TFTP env entries (~/.config/tvtool/entries) ---- */
static void entries_path(char*out,size_t n){
    const char*d=g_get_user_config_dir();
    snprintf(out,n,"%s/tvtool/entries",d?d:"");
}
static void entries_save(void){
    if(!g_srvip)return;
    char path[700];entries_path(path,sizeof path);
    const char*d=g_get_user_config_dir();char dir[600];
    snprintf(dir,sizeof dir,"%s/tvtool",d?d:"");g_mkdir_with_parents(dir,0755);
    FILE*f=fopen(path,"w");if(!f)return;
    fprintf(f,"serverip=%s\nipaddr=%s\nnetmask=%s\n",
        gtk_entry_get_text(GTK_ENTRY(g_srvip)),
        gtk_entry_get_text(GTK_ENTRY(g_ipaddr)),
        gtk_entry_get_text(GTK_ENTRY(g_netmask)));
    if(g_ssh_host)
        fprintf(f,"ssh_host=%s\nssh_port=%s\nssh_user=%s\n",
            gtk_entry_get_text(GTK_ENTRY(g_ssh_host)),
            gtk_entry_get_text(GTK_ENTRY(g_ssh_port)),
            gtk_entry_get_text(GTK_ENTRY(g_ssh_user)));
    fclose(f);
}
static void entries_load(void){
    char path[700];entries_path(path,sizeof path);
    FILE*f=fopen(path,"r");if(!f)return;
    char k[64],v[128];
    while(fscanf(f,"%63[^=]=%127[^\n]\n",k,v)==2){
        GtkWidget*e=!strcmp(k,"serverip")?g_srvip:!strcmp(k,"ipaddr")?g_ipaddr:!strcmp(k,"netmask")?g_netmask:
            !strcmp(k,"ssh_host")?g_ssh_host:!strcmp(k,"ssh_port")?g_ssh_port:!strcmp(k,"ssh_user")?g_ssh_user:NULL;
        if(e&&*v)gtk_entry_set_text(GTK_ENTRY(e),v);
    }
    fclose(f);
}

typedef struct { char *cmd; int wait; long delay_ms; char *expect; size_t rxmark; } SeqItem;
/* wait: 0=fire&forget, 1=wait U-Boot prompt, 2=fixed delay */
static GPtrArray *g_seq=NULL; static int g_seq_i=0, g_seq_state=0;
static guint g_seq_tid=0; static time_t g_seq_t0=0; static long g_seq_delay=0;
static int g_seq_timeout=300;

static char g_seq_msg[512]="idle";
static void seq_status(const char *fmt,...){
    char b[512];va_list ap;va_start(ap,fmt);vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
    snprintf(g_seq_msg,sizeof g_seq_msg,"%s",b);
    if(g_seq_status)gtk_label_set_text(GTK_LABEL(g_seq_status),b);
}
static void seq_clear(void){
    if(g_seq){for(guint i=0;i<g_seq->len;i++){SeqItem*s=g_ptr_array_index(g_seq,i);g_free(s->cmd);g_free(s->expect);g_free(s);}g_ptr_array_free(g_seq,TRUE);g_seq=NULL;}
    g_seq_i=0;g_seq_state=0;
    if(g_seq_tid){g_source_remove(g_seq_tid);g_seq_tid=0;}
}
static void seq_add(const char *cmd,int wait,long delay_ms){
    SeqItem*s=g_new0(SeqItem,1);s->cmd=g_strdup(cmd);s->wait=wait;s->delay_ms=delay_ms;
    if(!g_seq)g_seq=g_ptr_array_new();
    g_ptr_array_add(g_seq,s);
}
static void seq_addf(const char *fmt,int wait,long delay_ms,...){
    char b[640];va_list ap;va_start(ap,delay_ms);vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
    seq_add(b,wait,delay_ms);
}
/* attach an expected-output pattern to the LAST queued item: when its prompt
 * returns, the sequence ABORTS if the pattern never appeared in RX since the
 * command was sent (stale-DRAM guard for tftpboot/write.p.continue). */
static void seq_expect_last(const char *pat){
    if(!g_seq||!g_seq->len||!pat)return;
    SeqItem*s=g_ptr_array_index(g_seq,g_seq->len-1);
    g_free(s->expect);s->expect=g_strdup(pat);
}
static int rx_seen_since(const char *pat,size_t mark){
    size_t plen=strlen(pat),len=g_uart_len;
    if(mark<len){
        if(len-mark>=plen&&memmem(g_uart_buf+mark,len-mark,pat,plen))return 1;
        return 0; /* pattern must be NEW data — never match stale output */
    }
    /* mark invalidated by buffer wrap: search retained tail only */
    if(len>=plen&&memmem(g_uart_buf,len,pat,plen))return 1;
    return 0;
}
/* /proc/self/exe gains a " (deleted)" suffix when the binary was replaced
 * on disk (e.g. rebuilt while running) — strip it so respawn execs the
 * CURRENT file at that path, not the dead inode name. */
static void self_exe(char *out,size_t cap){
    ssize_t n=readlink("/proc/self/exe",out,cap-1);
    if(n<=0){out[0]=0;return;}
    out[n]=0;
    size_t l=strlen(out);
    const char*suf=" (deleted)";
    if(l>=strlen(suf)&&!strcmp(out+l-strlen(suf),suf))out[l-strlen(suf)]=0;
}
static int seq_busy(void){return g_seq_tid!=0;}
static gboolean seq_tick(gpointer _){
    if(!g_uart||!g_uart->alive){seq_status("aborted: uart closed");seq_clear();return G_SOURCE_REMOVE;}
    if(g_seq_state==1){ /* waiting for prompt */
        if(g_ub_prompt){
            SeqItem*cur=g_ptr_array_index(g_seq,g_seq_i);
            if(cur->expect&&!rx_seen_since(cur->expect,cur->rxmark)){
                seq_status("ABORT: '%s' not seen — refusing to continue (stale-data guard)",cur->expect);
                seq_clear();return G_SOURCE_REMOVE;
            }
            g_seq_state=0;g_seq_i++;
        }
        else if(time(NULL)-g_seq_t0>g_seq_timeout){seq_status("TIMEOUT waiting prompt");seq_clear();return G_SOURCE_REMOVE;}
        else return G_SOURCE_CONTINUE;
    }
    if(g_seq_state==2){ /* fixed delay */
        if(difftime(time(NULL),g_seq_t0)*1000.0>=g_seq_delay){g_seq_state=0;g_seq_i++;}
        else return G_SOURCE_CONTINUE;
    }
    if(g_seq_i>=(int)g_seq->len){seq_status("sequence done");seq_clear();return G_SOURCE_REMOVE;}
    SeqItem*it=g_ptr_array_index(g_seq,g_seq_i);
    g_ub_prompt=FALSE;g_seq_t0=time(NULL);g_seq_delay=it->delay_ms;
    it->rxmark=g_uart_len;
    char b[700];snprintf(b,sizeof b,"[%d/%d] %s",g_seq_i+1,(int)g_seq->len,it->cmd);
    seq_status("%s",b);
    char out[760];snprintf(out,sizeof out,"%s\r",it->cmd);conn_send(g_uart,out);
    if(it->wait==1)g_seq_state=1;else if(it->wait==2)g_seq_state=2;else g_seq_i++;
    return G_SOURCE_CONTINUE;
}
static void seq_start(void){
    if(g_seq_tid)g_source_remove(g_seq_tid);
    g_seq_i=0;g_seq_state=0;g_ub_prompt=FALSE;
    g_seq_tid=g_timeout_add(250,seq_tick,NULL);
}

static GtkWidget *g_spam_icon=NULL,*g_spam_lbl=NULL;
static void spam_ui(gboolean on){
    if(g_spam_icon)gtk_image_set_from_icon_name(GTK_IMAGE(g_spam_icon),
        on?"media-playback-stop":"media-playback-start",GTK_ICON_SIZE_BUTTON);
    if(g_spam_lbl)gtk_label_set_text(GTK_LABEL(g_spam_lbl),on?"Spam \\r: ON":"Spam \\r: OFF");
}
static void spam_start(void){
    g_ub_prompt=FALSE;
    if(!g_spam_tid)g_spam_tid=g_timeout_add(30,spam_tick,NULL);
    spam_ui(TRUE);
    if(g_ub_status)gtk_label_set_text(GTK_LABEL(g_ub_status),"spamming \\r ...");
}
static void spam_stop(void){
    if(g_spam_tid){g_source_remove(g_spam_tid);g_spam_tid=0;}
    spam_ui(FALSE);
}
static gboolean spam_tick(gpointer _){
    if(!g_uart||!g_uart->alive){spam_stop();return G_SOURCE_CONTINUE;}
    if(g_ub_prompt){spam_stop();return G_SOURCE_CONTINUE;} /* auto-stop on prompt */
    if(g_uart->fd>=0){ssize_t w=write(g_uart->fd,"\r",1);(void)w;}
    return G_SOURCE_CONTINUE;
}
static void on_spam_clicked(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(g_spam_tid)spam_stop();else spam_start();
}
static void on_autopatch_toggled(GtkToggleButton*t,gpointer d){
    (void)d;
    g_autopatch=gtk_toggle_button_get_active(t);
    g_autopatch_done=FALSE;
}
/* auto-patch: fire PATCH AUTH once per U-Boot session when the prompt appears */
static void maybe_autopatch(void){
    if(!g_autopatch||g_autopatch_done)return;
    if(!g_uart||!g_uart->alive)return;
    if(g_seq&&(int)g_seq->len>0)return; /* seq engine busy */
    g_autopatch_done=TRUE;
    queue_patch_seq();
    seq_status("auto-patch on prompt");
    seq_start();
    status_bar_msg("U-Boot prompt — auto PATCH AUTH queued");
}
/* go-custom: armed by GO CUSTOM button / 'tvctl.py gocustom'. Reboots the TV,
 * then when the U-Boot prompt appears queues the custom-rootfs boot
 * (KL_pristine.bin + p21 bootargs = 'rootfsboot'). Returns TRUE if it fired. */
/* queue the validated stock boot sequence (same as 'fullboot' ctl cmd) */
static void queue_fullboot_seq(void){
    seq_clear();
    seq_add("panel_pre_init",1,0);seq_add("SecureInit",1,0);
    seq_add("readArmFw",1,0);seq_add("readOptee",1,0);
    seq_add("readKL",1,0);seq_add("panel_post_init",1,0);
    seq_add("bootKL",1,0);
}
static gboolean maybe_go_custom(void){
    if(!g_go_custom)return FALSE;
    if(!g_uart||!g_uart->alive)return FALSE;
    if(g_seq&&(int)g_seq->len>0)return FALSE; /* seq engine busy */
    g_go_custom=FALSE;
    queue_boot_oad("/KL_pristine.bin","",OAD_ROOTFS_BA);
    seq_status("go-custom: prompt caught, custom rootfs boot queued");
    seq_start();
    status_bar_msg("U-Boot prompt — custom rootfs boot queued");
    return TRUE;
}
/* go-stock: armed by GO STOCK / 'tvctl.py gostock'. On the U-Boot prompt runs
 * the validated stock 'fullboot' sequence instead of relying on MBOOT
 * autoboot (which can stall in the panel-init loop after a custom boot). */
static gboolean maybe_go_stock(void){
    if(!g_go_stock)return FALSE;
    if(!g_uart||!g_uart->alive)return FALSE;
    if(g_seq&&(int)g_seq->len>0)return FALSE;
    g_go_stock=FALSE;
    queue_fullboot_seq();
    seq_status("go-stock: prompt caught, stock fullboot queued");
    seq_start();
    status_bar_msg("U-Boot prompt — stock fullboot queued");
    return TRUE;
}
/* RX chunks can split a pattern across reads (e.g. '>>#' arriving as
 * '>>' + '#'). uart_buf_add() already appended this chunk, so a pattern
 * counts only if it overlaps NEW data (positions >= len-chunk_n) —
 * otherwise a stale prompt in the tail would advance sequences early. */
static int rx_new_has(const char *pat,size_t chunk_n){
    size_t plen=strlen(pat),len=g_uart_len;
    if(!len||!plen)return 0;
    size_t prev=len>chunk_n?len-chunk_n:0;
    size_t start=prev>=plen-1?prev-(plen-1):0;
    const char *p=g_uart_buf+start,*end=g_uart_buf+len;
    while(p<end){
        const char *m=memmem(p,end-p,pat,plen);
        if(!m)return 0;
        if((size_t)(m-g_uart_buf)+plen>prev)return 1;
        p=m+1;
    }
    return 0;
}
static void scan_uboot_rx(const char *buf,gsize n){
    /* MBOOT warm-reboot hazard: "Panel init first!!" repeating without ever
     * reaching U-Boot = panel stuck, only a cold power-cycle escapes. */
    if(rx_new_has("Panel init first!!",n)||rx_new_has("Panle is not ready",n)){
        g_mboot_loop++;
        if(g_mboot_loop>=3&&g_ub_status)
            gtk_label_set_text(GTK_LABEL(g_ub_status),"MBOOT LOOP - cold power-cycle needed");
    }
    if(rx_new_has("Linux version",n))g_mboot_loop=0;
    /* prompt = '<< MStar >>#' — match the '>>#' tail (or full string); a bare
       'MStar' is too loose and fires early on MBOOT/bootlogo text, which
       consumes g_go_custom/g_go_stock before the real U-Boot prompt. */
    if(rx_new_has(">>#",n)||rx_new_has("MStar >>#",n)){
        g_ub_prompt=TRUE;g_mboot_loop=0;
        if(g_ub_status)gtk_label_set_text(GTK_LABEL(g_ub_status),"U-Boot prompt ready");
        if(!maybe_go_custom()&&!maybe_go_stock())maybe_autopatch();
    }else if(g_uart&&g_uart->alive&&!g_spam_tid&&(
        rx_new_has("Hit any key",n)||rx_new_has("U-Boot",n)||
        rx_new_has("MBOOT",n)||rx_new_has("BRAND:",n))){
        g_autopatch_done=FALSE; /* allow one auto-patch per boot */
        if(g_autospam_chk&&gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(g_autospam_chk))){
            /* new boot detected -> re-arm spam to catch the prompt (only if enabled) */
            spam_start();
            if(g_ub_status)gtk_label_set_text(GTK_LABEL(g_ub_status),"boot detected - spamming \\r ...");
        }
    }
}

/* ---- chunked TFTP image prep ---- */
static int prep_chunks(const char *path,const char *base){
    mkdir(UB_TMPDIR,0755);
    FILE*f=fopen(path,"rb");if(!f)return -1;
    fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);
    if(sz<=0){fclose(f);return -1;}
    int n=(int)((sz+UB_CHUNK-1)/UB_CHUNK);
    char buf[1<<20];
    for(int i=0;i<n;i++){
        char nm[512];snprintf(nm,sizeof nm,"%s/%s_%02d",UB_TMPDIR,base,i);
        FILE*o=fopen(nm,"wb");if(!o){fclose(f);return -1;}
        long rem=sz-(long)i*UB_CHUNK;long todo=rem<UB_CHUNK?rem:UB_CHUNK;
        while(todo>0){size_t want=todo>(long)sizeof buf?(long)sizeof buf:todo;
            size_t r=fread(buf,1,want,f);if(!r)break;fwrite(buf,1,r,o);todo-=r;}
        fclose(o);
    }
    fclose(f);return n;
}

static char *repo_root(void){
    char exe[512];ssize_t l=readlink("/proc/self/exe",exe,sizeof exe-1);
    if(l<0)return g_strdup("/home/wozt/dev/chiqtvhack");
    exe[l]=0;
    char*d=g_path_get_dirname(exe);        /* tools/tvtool */
    char*r=g_path_get_dirname(d);          /* tools */
    char*rr=g_path_get_dirname(r);         /* repo root */
    g_free(d);g_free(r);
    return rr;
}

static const char *PARTS[]={
    "MBOOT","MPOOL","MBOOTBAK","certificate","customer","customerbackup",
    "brickbackup","brickreserve","RTPM","KL","dtb","RFS","optee","armfw",
    "cacert","CONFIG","APP","MSLIB","cusdata","APPCACHE","oad",NULL};

static void flash_build(const char *part,const char *base,int nchunks,long img_size){
    if(seq_busy()){seq_status("busy: a sequence is already running — not queueing flash");return;}
    seq_clear();
    seq_add("estart",1,0);
    for(int i=0;i<nchunks;i++){
        seq_addf("tftpboot %s %s_%02d",1,0,UB_TFTP_ADDR,base,i);
        seq_expect_last("Bytes transferred");   /* abort before write if TFTP failed */
        long off=(long)i*(UB_CHUNK/512);           /* 512B blocks */
        long cnt=img_size-(long)i*UB_CHUNK; if(cnt>UB_CHUNK)cnt=UB_CHUNK;
        seq_addf("mmc write.p.continue %s %s %lX %lX",1,0,UB_TFTP_ADDR,part,off,cnt);
        seq_expect_last("written: OK");          /* abort if eMMC write failed */
    }
    seq_status("queued: estart + %d tftpboot/write pairs -> %s",nchunks,part);
    seq_start();
}

static void on_flash_prep(GtkButton*b,gpointer d){
    const char*img=gtk_entry_get_text(GTK_ENTRY(g_img_entry));
    const char*base=gtk_entry_get_text(GTK_ENTRY(g_tftp_entry));
    if(!img||!*img){seq_status("pick an image file first");return;}
    if(!base||!*base)base="img";
    struct stat st;if(stat(img,&st)<0){seq_status("file not found: %s",img);return;}
    char clean[128];int ci=0;for(const char*p=base;*p&&ci<120;p++)
        clean[ci++]=(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-'?*p:'_';
    clean[ci]=0;
    seq_status("splitting %s ...",img);
    while(gtk_events_pending())gtk_main_iteration();
    int n=prep_chunks(img,clean);
    if(n<0){seq_status("chunk split failed");return;}
    seq_status("%d chunks in %s -> run:  sudo cp %s/%s_* /srv/tftp/ && sudo chmod 644 /srv/tftp/%s_*",n,UB_TMPDIR,UB_TMPDIR,clean,clean);
}
static void on_browse(GtkButton*b,gpointer d){
    GtkWidget*dlg=gtk_file_chooser_dialog_new("Select image",GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(b))),GTK_FILE_CHOOSER_ACTION_OPEN,"_Cancel",GTK_RESPONSE_CANCEL,"_Open",GTK_RESPONSE_ACCEPT,NULL);
    if(gtk_dialog_run(GTK_DIALOG(dlg))==GTK_RESPONSE_ACCEPT){
        char*f=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        gtk_entry_set_text(GTK_ENTRY(g_img_entry),f);g_free(f);
    }
    gtk_widget_destroy(dlg);
}
static void on_dump_rx(GtkButton*b,gpointer d){
    (void)d;
    if(!g_uart_len){status_bar_msg("UART buffer empty");return;}
    GtkWidget*win=gtk_widget_get_toplevel(GTK_WIDGET(b));
    GtkWidget*dlg=gtk_file_chooser_dialog_new("Save UART capture",GTK_WINDOW(win),GTK_FILE_CHOOSER_ACTION_SAVE,"_Cancel",GTK_RESPONSE_CANCEL,"_Save",GTK_RESPONSE_ACCEPT,NULL);
    char def[600];snprintf(def,sizeof def,"uart_capture_%ld.bin",(long)time(NULL));
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg),def);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg),TRUE);
    if(gtk_dialog_run(GTK_DIALOG(dlg))==GTK_RESPONSE_ACCEPT){
        char*f=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        FILE*o=fopen(f,"wb");
        if(o){fwrite(g_uart_buf,1,g_uart_len,o);fclose(o);
            status_bar_msg("saved %zu bytes -> %s",g_uart_len,f);}
        else status_bar_msg("cannot write %s",f);
        g_free(f);
    }
    gtk_widget_destroy(dlg);
}
static void on_copy_rx(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart_len){status_bar_msg("UART buffer empty");return;}
    gchar*txt=utf8_sanitize(g_uart_buf,g_uart_len);
    GtkClipboard*cb=gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(cb,txt,-1);
    status_bar_msg("copied %zu UART bytes to clipboard",g_uart_len);
    g_free(txt);
}
static void uart_dev_list_fill(GtkComboBoxText*cb){
    char*cur=gtk_combo_box_text_get_active_text(cb);
    gtk_combo_box_text_remove_all(cb);
    const char*pats[]={"/dev/ttyUSB[0-9]","/dev/ttyACM[0-9]",NULL};
    int n=0;
    for(int i=0;pats[i];i++){
        glob_t g={0};
        if(glob(pats[i],0,NULL,&g)==0){
            for(int j=0;j<(int)g.gl_pathc;j++){
                gtk_combo_box_text_append(cb,g.gl_pathv[j],g.gl_pathv[j]);n++;
            }
        }
        globfree(&g);
    }
    if(!n){gtk_combo_box_text_append(cb,"/dev/ttyUSB0","/dev/ttyUSB0");n=1;}
    int act=0;
    if(cur){
        GtkTreeModel*m=gtk_combo_box_get_model(GTK_COMBO_BOX(cb));
        GtkTreeIter it;int i=0;
        if(gtk_tree_model_get_iter_first(m,&it)){
            do{
                char*id=NULL;gtk_tree_model_get(m,&it,0,&id,-1);
                if(id&&!strcmp(id,cur)){act=i;g_free(id);break;}
                g_free(id);i++;
            }while(gtk_tree_model_iter_next(m,&it));
        }
        g_free(cur);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb),act);
}
static void on_dev_refresh(GtkButton*b,gpointer d){
    (void)b;(void)d;
    uart_dev_list_fill(GTK_COMBO_BOX_TEXT(g_dev_combo));
    if(g_uart_status)gtk_label_set_text(GTK_LABEL(g_uart_status),"ports refreshed");
}
typedef struct{char part[32],base[128];int n;long sz;}FlashReq;
static void flash_req_exec(GtkButton*b,gpointer d){
    (void)b;FlashReq*r=d;if(!r)return;
    flash_build(r->part,r->base,r->n,r->sz);g_free(r);
}
static void on_flash_go(GtkButton*b,gpointer d){
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    const char*part=gtk_combo_box_get_active_id(GTK_COMBO_BOX(g_part_combo));
    const char*img=gtk_entry_get_text(GTK_ENTRY(g_img_entry));
    const char*base=gtk_entry_get_text(GTK_ENTRY(g_tftp_entry));
    if(!img||!*img||!part){seq_status("image + partition required");return;}
    if(!base||!*base)base="img";
    struct stat st;if(stat(img,&st)<0){seq_status("file not found");return;}
    /* verify chunks exist */
    char nm[512];snprintf(nm,sizeof nm,"%s/%s_00",UB_TMPDIR,base);
    if(access(nm,R_OK)<0){seq_status("no chunks - press PREP CHUNKS first");return;}
    int n=(int)((st.st_size+UB_CHUNK-1)/UB_CHUNK);
    FlashReq*r=g_new0(FlashReq,1);snprintf(r->part,sizeof r->part,"%s",part);
    snprintf(r->base,sizeof r->base,"%s",base);r->n=n;r->sz=st.st_size;
    char m[700];snprintf(m,sizeof m,
        "FLASH partition '%s' with %s (%d chunks, %ld bytes)?\n\n"
        "WARNING: overwrites the ENTIRE partition via U-Boot TFTP.\n"
        "Signed partition (APP/MSLIB/KL...) = PATCH AUTH required first.",
        part,img,n,st.st_size);
    confirm_run("Confirm flash",m,G_CALLBACK(flash_req_exec),r);
}
static void quick_send_cmd(const char*c){
    if(!c||!g_uart||!g_uart->alive)return;
    if(seq_busy()){seq_status("busy: sequence running — quick cmd refused");return;}
    seq_clear();seq_add(c,1,0);seq_start();
}
static void on_quick_exec_b(GtkButton*_,gpointer d){
    (void)_;if(d){quick_send_cmd((char*)d);g_free(d);}
}
static void on_quick_exec(GtkButton*b,gpointer d){
    (void)d;
    const char*c=g_object_get_data(G_OBJECT(b),"cmd");if(!c)return;
    quick_send_cmd(c);
}
static void on_quick(GtkButton*b,gpointer d){
    (void)d;
    const char*c=g_object_get_data(G_OBJECT(b),"cmd");if(!c)return;
    if(!strcmp(c,"nstar")||!strcmp(c,"reset")){
        char m[300];
        snprintf(m,sizeof m,"Run '%s'?\n\n%s",c,
            !strcmp(c,"nstar")?"Runs the official MstarUpgrade.bin update found in oad — rewrites partitions + secure info.":
                               "Reboots the TV immediately (returns to bootloader).");
        confirm_run("Confirm U-Boot command",m,G_CALLBACK(on_quick_exec_b),g_strdup(c));
        return;
    }
    on_quick_exec(b,NULL);
}
/* full MBOOT-equivalent manual boot — only when autoboot was interrupted */
static void on_full_boot_exec(GtkButton*b,gpointer d);
static void on_full_boot_oad_exec(GtkButton*b,gpointer d);
static void on_full_boot(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    confirm_run("Full manual boot","Queue the complete MBOOT-equivalent boot sequence?\n\npanel_pre_init; SecureInit; readArmFw; readOptee; readKL; panel_post_init; bootKL\n\nUse ONLY when U-Boot autoboot was interrupted (normal boot does this itself). Missing panel steps caused the DirectFB/input crash.",G_CALLBACK(on_full_boot_exec),NULL);
}
static void on_full_boot_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    seq_clear();
    seq_add("panel_pre_init",1,0);
    seq_add("SecureInit",1,0);
    seq_add("readArmFw",1,0);
    seq_add("readOptee",1,0);
    seq_add("readKL",1,0);
    seq_add("panel_post_init",1,0);
    seq_add("bootKL",1,0);
    seq_status("full boot sequence queued");
    seq_start();
}
/* custom boot: load a uImage container from /OAD (ext4) instead of readKL.
   Optional: custom dtb file in /OAD (else stock dtb partition), custom
   bootargs string (else stock env bootargs). */
static const char *oad_field(GtkWidget*w,const char*dflt){
    const char*t=w?gtk_entry_get_text(GTK_ENTRY(w)):NULL;
    return (t&&*t)?t:dflt;
}
static void queue_boot_oad(const char*img,const char*dtb,const char*ba){
    seq_clear();
    seq_add("panel_pre_init",1,0);
    seq_add("SecureInit",1,0);
    seq_add("readArmFw",1,0);
    seq_add("readOptee",1,0);
    seq_add("panel_post_init",1,0);
    if(dtb&&*dtb)seq_addf("ext4load mmc 0:21 0x23000000 %s",1,0,dtb);
    else seq_add("mmc read.p 0x23000000 dtb 0x100000",1,0);
    seq_addf("ext4load mmc 0:21 0x37100000 %s",1,0,img);
    if(ba&&*ba)seq_addf("setenv bootargs %s",1,0,ba);
    seq_add("bootKL",1,0);
}
static void on_full_boot_oad(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    const char*f=oad_field(g_oad_img,"/KL_pristine.bin");
    const char*dtb=oad_field(g_oad_dtb,"");
    const char*ba=oad_field(g_oad_ba,"");
    char dtbcmd[160],msg[1024];
    if(dtb&&*dtb)snprintf(dtbcmd,sizeof dtbcmd,"ext4load mmc 0:21 0x23000000 %s",dtb);
    else snprintf(dtbcmd,sizeof dtbcmd,"mmc read.p 0x23000000 dtb 0x100000");
    snprintf(msg,sizeof msg,"Queue custom boot from /OAD?\n\npanel_pre_init; SecureInit; readArmFw; readOptee; panel_post_init; %s; ext4load mmc 0:21 0x37100000 %s%s%s; bootKL\n\nImage must exist inside /OAD (ext4). Optional dtb file / custom bootargs (e.g. root=/dev/mmcblk0p21 rootfstype=ext4 rw for the custom rootfs).",
        dtbcmd,f,ba&&*ba?"; setenv bootargs ":"",ba?ba:"");
    confirm_run("Full boot from /OAD",msg,G_CALLBACK(on_full_boot_oad_exec),NULL);
}
static void on_full_boot_oad_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    queue_boot_oad(oad_field(g_oad_img,"/KL_pristine.bin"),
                   oad_field(g_oad_dtb,""),oad_field(g_oad_ba,""));
    seq_status("full boot from /OAD queued");
    seq_start();
}
static void on_rootfs_boot_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    queue_boot_oad("/KL_pristine.bin","",OAD_ROOTFS_BA);
    seq_status("custom rootfs boot queued");
    seq_start();
}
static void on_rootfs_boot(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    confirm_run("Custom rootfs boot","Queue custom rootfs boot?\n\nKL_pristine.bin + validated p21 bootargs (root=/dev/mmcblk0p21 ext4, static IP .154, dropbear+ttylink prompt). One-click equivalent of 'tvctl.py rootfsboot'.",
        G_CALLBACK(on_rootfs_boot_exec),NULL);
}
/* ---- one-click OS mode switch: stock <-> custom ---- */
static void on_go_custom_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    g_go_custom=TRUE;g_autopatch_done=FALSE;
    spam_start(); /* arm \r spam so the U-Boot prompt is caught after reboot */
    const char*how=reboot_tv();
    status_bar_msg("GO CUSTOM armed (%s) — custom rootfs boots when the U-Boot prompt appears",
                   how?how:"reboot pending");
}
static void on_go_custom(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(g_mboot_loop>=3){seq_status("MBOOT loop - cold power-cycle the TV first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    confirm_run("GO CUSTOM (stock -> custom)",
        "Reboot the TV then auto-boot the CUSTOM rootfs?\n\nReboots, catches the U-Boot prompt (\\r spam), then queues KL_pristine.bin + p21 bootargs — lands in the custom OS (static IP .154, dropbear SSH).\n\nSame as 'tvctl.py gocustom'.",
        G_CALLBACK(on_go_custom_exec),NULL);
}
static void on_go_stock_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    g_go_stock=TRUE;g_autopatch_done=FALSE;
    spam_start();
    const char*how=reboot_tv();
    status_bar_msg("GO STOCK armed (%s) — stock fullboot when the U-Boot prompt appears",
                   how?how:"reboot pending");
}
static void on_go_stock(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(g_mboot_loop>=3){seq_status("MBOOT loop - cold power-cycle the TV first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    confirm_run("GO STOCK (custom -> stock)",
        "Reboot the TV back to the STOCK OS?\n\nReboots, catches the U-Boot prompt (\\r spam), then runs the validated stock fullboot sequence — guaranteed stock firmware even if MBOOT autoboot stalls.\n\nSame as 'tvctl.py gostock'.",
        G_CALLBACK(on_go_stock_exec),NULL);
}
/* ---- system control: poweroff / restart GUI / quit ---- */
static void on_poweroff_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    const char*how=poweroff_tv();
    status_bar_msg(how?"poweroff via %s — next power-on is a COLD boot (avoids warm-reboot MBOOT hazard)":"no channel for poweroff",how?how:"");
}
static void on_poweroff(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("Power off TV",
        "Power off the TV completely?\n\nUses SSH/TCP/UART. Next power-on is a COLD boot — the safe path (avoids the warm-reboot MBOOT panel loop).",
        G_CALLBACK(on_poweroff_exec),NULL);
}
static void restartgui_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    char exe[512];self_exe(exe,sizeof exe);
    if(*exe){
        pid_t pid=fork();
        if(pid==0){
            execlp("sh","sh","-c",
                "i=0; while [ $i -lt 15 ]; do sleep 1; DISPLAY=${DISPLAY:-:0} \"$1\" && break; i=$((i+1)); done",
                "tvtool-restart",exe,(char*)NULL);
            _exit(1);
        }
    }
    gtk_main_quit();
}
static void on_restartgui(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("Restart tvtool",
        "Quit and relaunch tvtool?\n\nUART auto-reconnects on start; use 'tvctl.py uart' if needed.",
        G_CALLBACK(restartgui_exec),NULL);
}
static void quit_app_exec(GtkButton*b,gpointer d){(void)b;(void)d;gtk_main_quit();}
static void on_quit_app(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("Quit tvtool","Close tvtool?\n\nThe UART link drops; restart anytime with ./tvtool or tvctl.py against a new instance.",
        G_CALLBACK(quit_app_exec),NULL);
}
static void on_env_set(GtkButton*b,gpointer d){
    if(!g_uart||!g_uart->alive)return;
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    seq_clear();
    const char*s=gtk_entry_get_text(GTK_ENTRY(g_srvip));
    const char*ip=gtk_entry_get_text(GTK_ENTRY(g_ipaddr));
    const char*nm=gtk_entry_get_text(GTK_ENTRY(g_netmask));
    if(s&&*s)seq_addf("setenv serverip %s",0,0,s);
    if(ip&&*ip)seq_addf("setenv ipaddr %s",0,0,ip);
    if(nm&&*nm)seq_addf("setenv netmask %s",0,0,nm);
    seq_add("saveenv",1,0);seq_add("printenv",1,0);seq_start();
}
/* ---- known-image presets ---- */
static char *g_root=NULL;
static char *clean_base_name(const char*path){
    const char*base=strrchr(path,'/');base=base?base+1:path;
    char clean[128];int ci=0;for(const char*p=base;*p&&ci<120;p++)
        clean[ci++]=(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-'?*p:'_';
    clean[ci]=0;
    char*dot=strrchr(clean,'.');if(dot)*dot=0;
    return g_strdup(clean);
}
static void preset_flash_go(GtkButton*b,gpointer d);
static void preset_flash_abs(const char*path,const char*part){
    char*clean=clean_base_name(path);
    struct stat st;if(stat(path,&st)<0){seq_status("missing %s",path);g_free(clean);return;}
    seq_status("prepping %s ...",path);
    while(gtk_events_pending())gtk_main_iteration();
    int n=prep_chunks(path,clean);
    if(n<0){seq_status("prep failed: %s",path);g_free(clean);return;}
    seq_status("%d chunks ready in %s — sudo cp %s/%s_* /srv/tftp/",n,UB_TMPDIR,UB_TMPDIR,clean);
    flash_build(part,clean,n,st.st_size);
    g_free(clean);
}
static void preset_flash_confirm(const char*path,const char*part){
    char*data=g_strdup_printf("%s\t%s",path,part);
    char m[700];snprintf(m,sizeof m,
        "FLASH preset '%s' -> partition '%s'?\n\n%s\n\nWARNING: overwrites the entire partition.",
        strrchr(path,'/')?strrchr(path,'/')+1:path,part,path);
    confirm_run("Confirm preset flash",m,G_CALLBACK(preset_flash_go),data);
}
static void preset_flash_go(GtkButton*b,gpointer d){
    (void)b;if(!d)return;
    char buf[1200];snprintf(buf,sizeof buf,"%s",(char*)d);
    char*tab=strchr(buf,'\t');if(!tab)return;*tab=0;
    preset_flash_abs(buf,tab+1);g_free(d);
}
static void preset_flash(const char*rel,const char*part){
    if(!g_root)g_root=repo_root();
    char path[1024];snprintf(path,sizeof path,"%s/%s",g_root,rel);
    preset_flash_confirm(path,part);
}
/* custom MPOOL image: single-file tftpboot flow (like MPOOL restore) */
static void mpool_flash_go(GtkButton*b,gpointer d);
static void mpool_flash_confirm(const char*path){
    char m[700];snprintf(m,sizeof m,
        "FLASH custom MPOOL image '%s'?\n\nWARNING: rewrites the secure storage (signatures).",
        strrchr(path,'/')?strrchr(path,'/')+1:path);
    confirm_run("Confirm MPOOL flash",m,G_CALLBACK(mpool_flash_go),g_strdup(path));
}
static void mpool_flash_file(const char*path){
    char*clean=clean_base_name(path);
    /* keep extension for tftpboot filename */
    const char*base=strrchr(path,'/');base=base?base+1:path;
    char fn[160];int ci=0;for(const char*p=base;*p&&ci<150;p++)
        fn[ci++]=(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='.'||*p=='-'?*p:'_';
    fn[ci]=0;g_free(clean);
    struct stat st;if(stat(path,&st)<0||st.st_size>0x400000){seq_status("MPOOL img must exist and be <=4MB");return;}
    seq_status("MPOOL custom: sudo cp '%s' /srv/tftp/%s  then FLASH",path,fn);
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    seq_clear();seq_add("estart",1,0);
    seq_addf("tftpboot 0x24000000 %s",1,0,fn);
    seq_expect_last("Bytes transferred");
    seq_add("mmc write.p.continue 0x24000000 MPOOL 0 200000",1,0);
    seq_expect_last("written: OK");
    seq_add("reset",0,0);seq_status("MPOOL custom queued (%s)",fn);seq_start();
}
static void mpool_flash_go(GtkButton*b,gpointer d){
    (void)b;if(!d)return;
    mpool_flash_file((char*)d);g_free(d);
}
static void on_preset_browse(GtkButton*b,gpointer d){
    const char*part=(const char*)g_object_get_data(G_OBJECT(b),"part");
    if(!part)return;
    GtkWidget*dlg=gtk_file_chooser_dialog_new("Select image file",GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(b))),GTK_FILE_CHOOSER_ACTION_OPEN,"_Cancel",GTK_RESPONSE_CANCEL,"_Flash",GTK_RESPONSE_ACCEPT,NULL);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg),g_root?g_root:"/home/wozt/dev/chiqtvhack");
    if(gtk_dialog_run(GTK_DIALOG(dlg))==GTK_RESPONSE_ACCEPT){
        char*f=gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if(!strcmp(part,"MPOOL"))mpool_flash_confirm(f);else preset_flash_confirm(f,part);
        g_free(f);
    }
    gtk_widget_destroy(dlg);
}
static void on_preset_mpool_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_root)g_root=repo_root();
    char path[1024];snprintf(path,sizeof path,"%s/analysis/backups/MPOOL_orig.bin",g_root);
    if(access("/srv/tftp/MPOOL_orig.bin",R_OK)<0)
        seq_status("first: sudo cp %s /srv/tftp/MPOOL_orig.bin",path);
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    seq_clear();seq_add("estart",1,0);
    seq_add("tftpboot 0x24000000 MPOOL_orig.bin",1,0);
    seq_expect_last("Bytes transferred");
    seq_add("mmc write.p.continue 0x24000000 MPOOL 0 200000",1,0);
    seq_expect_last("written: OK");
    seq_add("reset",0,0);seq_status("MPOOL restore queued");seq_start();
}
static void on_preset_mpool(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("MPOOL restore","Re-flash MPOOL_orig.bin (secure storage)?\n\nFixes the signatures if store_secure_info corrupted them — or overwrites them if the image is wrong.",G_CALLBACK(on_preset_mpool_exec),NULL);
}
/* ---- diff flash: per-extent CRC compare then single diff blob ---- */
#define DIF_LOGSZ 65536
static char g_dif_log[DIF_LOGSZ]; static size_t g_dif_len=0;
static unsigned int g_dif_crc_tab[256]; static int g_dif_crc_ready=0;
static void dif_crc_init(void){
    if(g_dif_crc_ready)return;g_dif_crc_ready=1;
    for(unsigned int i=0;i<256;i++){unsigned int c=i;
        for(int k=0;k<8;k++)c=c&1?0xEDB88320u^(c>>1):c>>1;g_dif_crc_tab[i]=c;}
}
static unsigned int dif_crc32(const unsigned char*p,size_t n){
    dif_crc_init();unsigned int c=0xFFFFFFFFu;
    for(size_t i=0;i<n;i++)c=g_dif_crc_tab[(c^p[i])&0xFF]^(c>>8);
    return c^0xFFFFFFFFu;
}
static void diff_uart_rx(const char*buf,gsize n){
    /* keep printable tail of uart stream for crc32 parsing */
    for(gsize i=0;i<n;i++){
        unsigned char ch=buf[i];
        if(ch=='\r')continue;
        if(g_dif_len>=DIF_LOGSZ-1){memmove(g_dif_log,g_dif_log+DIF_LOGSZ/2,DIF_LOGSZ/2);g_dif_len-=DIF_LOGSZ/2;}
        g_dif_log[g_dif_len++]=(ch>=32&&ch<127)?ch:' ';
    }
    g_dif_log[g_dif_len]=0;
}
/* find last 8-hex token in uart log tail */
static int dif_parse_crc(unsigned int*out){
    const char*tail=g_dif_log+ (g_dif_len>2048? g_dif_len-2048:0);
    const char*p=strstr(tail,"crc32"); /* case-insensitive-ish fallback below */
    (void)p;
    /* scan backwards for 0x followed by 8 hex */
    for(const char*q=g_dif_log+g_dif_len-9;q>=g_dif_log;q--){
        if(q[0]=='0'&&(q[1]=='x'||q[1]=='X')){
            int ok=1;unsigned int v=0;
            for(int k=2;k<10;k++){char c=q[k];int d;
                if(c>='0'&&c<='9')d=c-'0';else if(c>='a'&&c<='f')d=c-'a'+10;else if(c>='A'&&c<='F')d=c-'A'+10;else{ok=0;break;}
                v=(v<<4)|d;}
            if(ok&&q+10<=g_dif_log+g_dif_len){*out=v;return 1;}
        }
        if(q<g_dif_log+g_dif_len-9)break;
    }
    return 0;
}

typedef struct{long off;long size;unsigned int local_crc;unsigned int emmc_crc;int state;}DifExt;
/* state: 0=pending,1=read sent,2=crc sent,3=done-same,4=done-diff,5=error */
static DifExt*g_dif=NULL;static int g_dif_n=0,g_dif_i=0,g_dif_phase=0;
static long g_dif_ext=0x400000;static char g_dif_part[32]={0};
static char*g_dif_imgpath=NULL;static FILE*g_dif_img=NULL;
static guint g_dif_tid=0;static time_t g_dif_t0=0;static int g_dif_stage_to=180;
static GtkWidget*g_dif_status=NULL,*g_dif_combo=NULL;

static char g_dif_msg[512]="idle";
static void dif_status(const char*f,...){
    char b[512];va_list ap;va_start(ap,f);vsnprintf(b,sizeof b,f,ap);va_end(ap);
    snprintf(g_dif_msg,sizeof g_dif_msg,"%s",b);
    if(g_dif_status)gtk_label_set_text(GTK_LABEL(g_dif_status),b);
}
static void dif_reset(void){
    if(g_dif_tid){g_source_remove(g_dif_tid);g_dif_tid=0;}
    g_dif_i=0;g_dif_phase=0;
    if(g_dif_img)fclose(g_dif_img);g_dif_img=NULL;
    g_free(g_dif_imgpath);g_dif_imgpath=NULL;
}
static void dif_send(const char*fmt,...){
    char b[600];va_list ap;va_start(ap,fmt);vsnprintf(b,sizeof b,fmt,ap);va_end(ap);
    char o[700];snprintf(o,sizeof o,"%s\r",b);conn_send(g_uart,o);
    g_dif_t0=time(NULL);g_ub_prompt=FALSE;
}
/* stage timeouts: read extent, crc, tftp, write */
static int dif_stage_timeout(void){return g_dif_stage_to;}

static gboolean dif_tick(gpointer _){
    if(!g_uart||!g_uart->alive){dif_status("aborted: uart closed");dif_reset();return G_SOURCE_REMOVE;}
    if(g_dif_phase==0){ /* send mmc read for extent i */
        if(g_dif_i>=g_dif_n){dif_status("scan done");dif_reset();return G_SOURCE_REMOVE;}
        DifExt*e=&g_dif[g_dif_i];e->state=1;
        dif_send("mmc read.p.continue %s %s %lX %lX",UB_TFTP_ADDR,g_dif_part,e->off/512,e->size);
        g_dif_phase=1;g_dif_stage_to=180;return G_SOURCE_CONTINUE;
    }
    if(!g_ub_prompt){
        if(time(NULL)-g_dif_t0>dif_stage_timeout()){dif_status("TIMEOUT stage %d extent %d",g_dif_phase,g_dif_i);dif_reset();return G_SOURCE_REMOVE;}
        return G_SOURCE_CONTINUE;
    }
    if(g_dif_phase==1){ /* read done -> crc32 */
        DifExt*e=&g_dif[g_dif_i];e->state=2;
        dif_send("crc32 %s 0x%lX",UB_TFTP_ADDR,e->size);
        g_dif_phase=2;g_dif_stage_to=60;return G_SOURCE_CONTINUE;
    }
    if(g_dif_phase==2){ /* crc done -> parse + local crc + next */
        DifExt*e=&g_dif[g_dif_i];
        unsigned int ec=0;
        if(dif_parse_crc(&ec))e->emmc_crc=ec;else e->emmc_crc=0xDEADBEEF;
        /* local crc: read extent from image */
        if(g_dif_img){
            unsigned char*buf=malloc(e->size);
            fseeko(g_dif_img,e->off,SEEK_SET);
            size_t r=fread(buf,1,e->size,g_dif_img);
            e->local_crc=(r==e->size)?dif_crc32(buf,e->size):0xDEADBEEF;
            free(buf);
        }else e->local_crc=0xDEADBEEF;
        e->state=(e->emmc_crc==e->local_crc)?3:4;
        int pc=0;for(int k=0;k<=g_dif_i;k++)if(g_dif[k].state==3)pc++;
        dif_status("scan %d/%d  same=%d diff=%d",g_dif_i+1,g_dif_n,pc,g_dif_i+1-pc);
        g_dif_i++;g_dif_phase=0;return G_SOURCE_CONTINUE;
    }
    return G_SOURCE_CONTINUE;
}

static void dif_start_scan(const char*part,const char*img,long imgsize,long ext){
    if(!g_uart||!g_uart->alive){dif_status("connect UART first");return;}
    dif_reset();
    g_dif_ext=ext;strncpy(g_dif_part,part,sizeof g_dif_part-1);
    g_dif_imgpath=g_strdup(img);g_dif_img=fopen(img,"rb");
    if(!g_dif_img){dif_status("cannot open %s",img);return;}
    g_dif_n=(int)((imgsize+ext-1)/ext);
    g_dif=g_new0(DifExt,g_dif_n);
    for(int i=0;i<g_dif_n;i++){g_dif[i].off=(long)i*ext;
        g_dif[i].size=(imgsize-g_dif[i].off<ext)?imgsize-g_dif[i].off:ext;}
    dif_status("scanning %s: %d extents of %ld bytes ...",part,g_dif_n,ext);
    g_dif_tid=g_timeout_add(300,dif_tick,NULL);
}

/* build diff blob: [u32 magic][u32 n][n x {u64 off,u64 size}] + raw data */
static char *dif_build_blob(long*out_size){
    int nd=0;for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4)nd++;
    if(!nd)return NULL;
    long hdr=8+(long)nd*16;
    long total=hdr;for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4)total+=g_dif[i].size;
    unsigned char*buf=malloc(total);if(!buf)return NULL;
    unsigned char*p=buf;
    *(unsigned int*)p=0x51444843; /* 'CHDQ' */p+=4;
    *(unsigned int*)p=nd;p+=4;
    for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4){
        *(unsigned long long*)p=g_dif[i].off;p+=8;
        *(unsigned long long*)p=g_dif[i].size;p+=8;}
    for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4){
        fseeko(g_dif_img,g_dif[i].off,SEEK_SET);
        size_t r=fread(p,1,g_dif[i].size,g_dif_img);p+=r;}
    *out_size=total;return (char*)buf;
}

static void dif_seq_go(GtkButton*b,gpointer d);
static void dif_flash_go(GtkButton*b,gpointer d){
    if(!g_uart||!g_uart->alive){dif_status("connect UART first");return;}
    if(!g_dif||!g_dif_n){dif_status("run SCAN first");return;}
    int nd=0;for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4)nd++;
    if(!nd){dif_status("no differences - nothing to flash");return;}
    char path[512];snprintf(path,sizeof path,"%s/diff_%s.bin",UB_TMPDIR,g_dif_part);
    if(access(path,R_OK)!=0){
        /* first press: build the blob, user must copy it to /srv/tftp */
        long bsz=0;char*blob=dif_build_blob(&bsz);if(!blob){dif_status("blob build failed");return;}
        FILE*f=fopen(path,"wb");if(!f){free(blob);dif_status("cannot write %s",path);return;}
        fwrite(blob,1,bsz,f);fclose(f);free(blob);
        dif_status("%d extents differ (%ld bytes) -> %s ; now: sudo cp %s /srv/tftp/ then press FLASH diff again",nd,bsz,path,path);
        return;
    }
    char m[400];snprintf(m,sizeof m,
        "FLASH diff blob -> partition '%s' (%d different extents)?\n\nOnly writes the modified blocks, but WARNING: overwrites these eMMC areas.",
        g_dif_part,nd);
    confirm_run("Confirm diff flash",m,G_CALLBACK(dif_seq_go),NULL);
}
static void dif_seq_go(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive||!g_dif||!g_dif_n)return;
    int nd=0;for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4)nd++;
    if(!nd)return;
    dif_status("diff blob ready, flashing %d extents ...",nd);
    if(seq_busy()){dif_status("busy: sequence already running");return;}
    /* queue: estart, tftpboot, per-extent writes */
    seq_clear();seq_add("estart",1,0);
    char bn[300];snprintf(bn,sizeof bn,"diff_%s.bin",g_dif_part);
    seq_addf("tftpboot %s %s",1,0,UB_TFTP_ADDR,bn);
    seq_expect_last("Bytes transferred");
    long hdr=8+(long)nd*16,doff=hdr;
    for(int i=0;i<g_dif_n;i++)if(g_dif[i].state==4){
        char cmd[300];
        snprintf(cmd,sizeof cmd,"mmc write.p.continue 0x%lX %s %lX %lX",
                 0x40000000UL+doff,g_dif_part,g_dif[i].off/512,g_dif[i].size);
        seq_add(cmd,1,0);seq_expect_last("written: OK");doff+=g_dif[i].size;}
    seq_start();
}
static void on_dif_scan(GtkButton*b,gpointer d){
    const char*part=gtk_combo_box_get_active_id(GTK_COMBO_BOX(g_part_combo));
    const char*img=gtk_entry_get_text(GTK_ENTRY(g_img_entry));
    if(!part||!img||!*img){dif_status("partition + image required");return;}
    struct stat st;if(stat(img,&st)<0){dif_status("file not found");return;}
    long ext=0x400000;
    const char*es=gtk_combo_box_get_active_id(GTK_COMBO_BOX(g_dif_combo));
    if(es)ext=strtol(es,NULL,0);
    dif_start_scan(part,img,st.st_size,ext);
}
static void on_dif_cancel(GtkButton*b,gpointer d){dif_reset();dif_status("cancelled");}

/* runtime auth-bypass patch: Secure_doAuthentication -> return 0 */
static void on_auth_patch_exec(GtkButton*b,gpointer d){
    (void)b;(void)d;
    if(!g_uart||!g_uart->alive){seq_status("connect UART first");return;}
    if(seq_busy()){seq_status("busy: sequence already running");return;}
    queue_patch_seq();
    seq_status("auth patch queued - expect e59fc3f0/e92d4ef0 then e3a00000/e12fff1e");
    seq_start();
}
static void on_auth_patch(GtkButton*b,gpointer d){
    (void)b;(void)d;
    confirm_run("PATCH AUTH (bypass secure boot)",
        "Runtime patch U-Boot in DRAM: Secure_doAuthentication will always return success.\n\n"
        "Bypasses RSA auth of signed partitions WITHOUT touching eMMC (lost on reboot).\n"
        "Do not modify KL/armfw/optee. Continue?",
        G_CALLBACK(on_auth_patch_exec),NULL);
}

static void on_preset_customer(GtkButton*b,gpointer d){preset_flash("analysis/official-u43h7l/customer_live.img","customer");}
static void on_preset_cusdata(GtkButton*b,gpointer d){preset_flash("analysis/backups/cusdata_factory.img","cusdata");}

int main(int argc,char**argv){
    signal(SIGPIPE,SIG_IGN);
    /* singleton: two instances (GUI + --headless) opening the same ttyUSB
     * split the byte stream — each reader steals half the bytes and the
     * UART log becomes garbage ("uart parasite"). Refuse a second run. */
    {
        int lk=open("/tmp/tvtool.lock",O_RDWR|O_CREAT,0600);
        if(lk<0||flock(lk,LOCK_EX|LOCK_NB)<0){
            fprintf(stderr,"tvtool: another instance is already running "
                            "(use tvctl.py to drive it)\n");
            return 1;
        }
        /* fd stays open for the process lifetime — lock auto-releases */
    }
    /* headless mode: tvtool --headless [--dev /dev/ttyUSB0]
     * UART + /tmp/tvtool.sock control socket only, no GTK window.
     * Drive it with tvctl.py (send/recv/tail/patch/spam/status). */
    const char*dev=NULL;int headless=0;const char*tab=NULL;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--headless"))headless=1;
        else if(!strcmp(argv[i],"--dev")&&i+1<argc)dev=argv[++i];
        else if(!strncmp(argv[i],"--tab=",6))tab=argv[i]+6;
        else if(argv[i][0]!='-')dev=argv[i];
    }
    if(!dev)dev=find_uart_dev();
    log_open();
    if(headless){
        g_uart=conn_new_uart(dev,NULL,NULL);
        ctl_server_start();
        fprintf(stderr,"tvtool headless: uart=%s %s | ctl=%s\n",
            dev,g_uart?"open":"FAILED",CTL_SOCK);
        GMainLoop*l=g_main_loop_new(NULL,FALSE);
        g_main_loop_run(l);
        return 0;
    }
    gtk_init(&argc,&argv);
    setlocale(LC_MESSAGES,"C"); /* force English stock GTK texts (buttons, choosers) */
    srand(time(NULL));
    GtkWidget*win=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win),"CHiQ U43H7L Console");
    gtk_window_set_default_size(GTK_WINDOW(win),1500,1000);
    g_signal_connect(win,"destroy",G_CALLBACK(gtk_main_quit),NULL);
    g_signal_connect(win,"destroy",G_CALLBACK(geom_save),NULL);
    /* pack vertically: notebook + cmd bar */
    GtkWidget*vbox=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_container_add(GTK_CONTAINER(win),vbox);
    GtkWidget*nb=gtk_notebook_new();g_nb=nb;
    gtk_box_pack_start(GTK_BOX(vbox),nb,TRUE,TRUE,0);
    /* shortcuts: Ctrl+1/2/3 = top tabs (Console/WebUI/Presets), Ctrl+Shift+1/2/3 = Console sub-tabs (UART/SSH/Shell) */
    g_signal_connect(win,"key-press-event",G_CALLBACK(on_key_press),NULL);

    /* ===== Console tab: sub-tabs UART | SSH | Shell ===== */
    GtkWidget*cb=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_container_set_border_width(GTK_CONTAINER(cb),6);
    GtkWidget*cnb=gtk_notebook_new();g_cnb=cnb;
    gtk_box_pack_start(GTK_BOX(cb),cnb,TRUE,TRUE,0);
    /* --- UART sub-tab --- */
    GtkWidget*ub=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_container_set_border_width(GTK_CONTAINER(ub),6);
    /* toolbar: port selector + connect + spam */
    GtkWidget*cbar2=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(ub),cbar2,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(cbar2),gtk_label_new("port:"),FALSE,FALSE,0);
    g_dev_combo=gtk_combo_box_text_new();
    uart_dev_list_fill(GTK_COMBO_BOX_TEXT(g_dev_combo));
    gtk_widget_set_tooltip_text(g_dev_combo,"USB-serial adapter (CH340/CP210x) — auto-lists /dev/ttyUSB* and ttyACM*");
    gtk_box_pack_start(GTK_BOX(cbar2),g_dev_combo,FALSE,FALSE,0);
    GtkWidget*b=btn2("network-workgroup","Connect","Opens the UART serial port (115200 8N1) to the TV",G_CALLBACK(on_uart_connect),NULL);gtk_box_pack_start(GTK_BOX(cbar2),b,FALSE,FALSE,0);
    GtkWidget*rf=btn2("view-refresh","refresh","Re-scan the plugged serial ports (replug the adapter then refresh)",G_CALLBACK(on_dev_refresh),NULL);gtk_box_pack_start(GTK_BOX(cbar2),rf,FALSE,FALSE,0);
    g_uart_status=gtk_label_new("offline");gtk_box_pack_start(GTK_BOX(cbar2),g_uart_status,FALSE,FALSE,0);
    g_spam_btn=gtk_button_new();
    {
        GtkWidget*h=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_container_set_border_width(GTK_CONTAINER(h),3);
        g_spam_icon=gtk_image_new_from_icon_name("media-playback-start",GTK_ICON_SIZE_BUTTON);
        gtk_box_pack_start(GTK_BOX(h),g_spam_icon,FALSE,FALSE,0);
        g_spam_lbl=gtk_label_new("Spam \\r: OFF");
        gtk_box_pack_start(GTK_BOX(h),g_spam_lbl,FALSE,FALSE,0);
        gtk_container_add(GTK_CONTAINER(g_spam_btn),h);
    }
    g_signal_connect(g_spam_btn,"clicked",G_CALLBACK(on_spam_clicked),NULL);
    gtk_widget_set_tooltip_text(g_spam_btn,"Play/Stop: sends \\r every 30ms to catch the U-Boot prompt << MStar >># at boot — auto-stops on prompt. Manual only unless 'auto on boot' is checked.");
    gtk_box_pack_start(GTK_BOX(cbar2),g_spam_btn,FALSE,FALSE,0);
    g_autospam_chk=gtk_check_button_new_with_label("auto on boot");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_autospam_chk),FALSE);
    gtk_widget_set_tooltip_text(g_autospam_chk,"When checked, \\r spam re-arms automatically each time a TV boot is detected (Hit any key / U-Boot / MBOOT / BRAND:) to catch the U-Boot prompt. Off by default: spam stays manual via the button above.");
    gtk_box_pack_start(GTK_BOX(cbar2),g_autospam_chk,FALSE,FALSE,0);
    GtkWidget*drx=btn2("document-save-as","Dump RX","Saves the last 1MB of raw UART RX data (boot log, U-Boot output) to a file",G_CALLBACK(on_dump_rx),NULL);gtk_box_pack_start(GTK_BOX(cbar2),drx,FALSE,FALSE,0);
    GtkWidget*crx=btn2("edit-copy","Copy RX","Copies the last 1MB of UART RX data (sanitized text) to the clipboard",G_CALLBACK(on_copy_rx),NULL);gtk_box_pack_start(GTK_BOX(cbar2),crx,FALSE,FALSE,0);
    GtkWidget*rbx=btn2("system-shutdown","Reboot","Reboots the TV — order: SSH -> shell TCP -> UART -> WebUI (best effort)",G_CALLBACK(on_reboot_tv),NULL);gtk_box_pack_start(GTK_BOX(cbar2),rbx,FALSE,FALSE,0);
    /* vertical splitter: terminal on top, U-Boot controls below (draggable, FileZilla-style) */
    GtkWidget*vpaned=gtk_paned_new(GTK_ORIENTATION_VERTICAL);g_vpaned=vpaned;
    gtk_box_pack_start(GTK_BOX(ub),vpaned,TRUE,TRUE,0);
    /* top: terminal */
    GtkWidget*lb=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    GtkWidget*ulab=gtk_label_new("UART — type commands, Enter sends (115200)");
    gtk_widget_set_tooltip_text(ulab,"Raw serial console: everything the TV prints + you type U-Boot/shell commands directly");
    gtk_box_pack_start(GTK_BOX(lb),ulab,FALSE,FALSE,0);
    g_uart_term=mk_term();g_signal_connect(term_of(g_uart_term),"commit",G_CALLBACK(on_uart_commit),NULL);
    gtk_box_pack_start(GTK_BOX(lb),g_uart_term,TRUE,TRUE,0);
    GtkWidget*utb=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(lb),utb,FALSE,FALSE,0);
    GtkWidget*clr=btn2("edit-clear","Clear","Clears the terminal display (does not affect the connection)",G_CALLBACK(on_clear_term),NULL);
    g_object_set_data(G_OBJECT(clr),"term",g_uart_term);
    gtk_box_pack_start(GTK_BOX(utb),clr,FALSE,FALSE,0);
    GtkWidget*lf=btn2("go-bottom","LF","Sends LF (\\n) to the UART — useful for a serial Linux shell (Enter already sends \\r)",NULL,NULL);
    g_object_set_data(G_OBJECT(lf),"bytes","\n");g_signal_connect(lf,"clicked",G_CALLBACK(on_send_bytes),NULL);
    gtk_box_pack_start(GTK_BOX(utb),lf,FALSE,FALSE,0);
    GtkWidget*si=gtk_label_new("cli: tvctl.py (sock /tmp/tvtool.sock)");gtk_label_set_xalign(GTK_LABEL(si),0.0);
    gtk_widget_set_tooltip_text(si,"Devin can send UART commands via tvctl.py send/recv/tail/patch/spam/flash/reboot");
    gtk_box_pack_start(GTK_BOX(utb),si,TRUE,TRUE,0);
    gtk_paned_pack1(GTK_PANED(vpaned),lb,TRUE,FALSE);
    /* bottom: U-Boot controls — no scroll wrapper, paned resizes */
    GtkWidget*fb=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);gtk_container_set_border_width(GTK_CONTAINER(fb),8);
    gtk_paned_pack2(GTK_PANED(vpaned),fb,FALSE,FALSE);
    /* controls */
    GtkWidget*r0=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r0,FALSE,FALSE,0);
    GtkWidget*ulab2=gtk_label_new("U-Boot:");gtk_box_pack_start(GTK_BOX(r0),ulab2,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(ulab2,"U-Boot prompt state — 'no prompt' until << MStar >># is caught (use Spam \\r at boot)");
    g_ub_status=gtk_label_new("no prompt");gtk_box_pack_start(GTK_BOX(r0),g_ub_status,FALSE,FALSE,0);
    /* quick uboot cmds row1 */
    GtkWidget*r4=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r4,FALSE,FALSE,0);
    const char*qc[]={"estart","printenv","saveenv","reset","nstar","version",NULL};
    for(int i=0;qc[i];i++){
        const char*c=qc[i];GtkWidget*x=btn2(icon_for_cmd(c),c,NULL,NULL,NULL);
        g_object_set_data_full(G_OBJECT(x),"cmd",g_strdup(c),g_free);
        g_signal_connect(x,"clicked",G_CALLBACK(on_quick),NULL);
        char*tt=NULL;
        if(!strcmp(c,"estart"))tt="Boots the kernel from the KL partition (normal boot)";
        else if(!strcmp(c,"printenv"))tt="Prints the U-Boot environment variables (serverip, bootcmd...)";
        else if(!strcmp(c,"saveenv"))tt="Saves the env variables to flash (persistent)";
        else if(!strcmp(c,"reset"))tt="Reboots the TV — goes back through the bootloader";
        else if(!strcmp(c,"nstar"))tt="Runs the official MstarUpgrade.bin update found in oad/ — rewrites partitions + secure info";
        else if(!strcmp(c,"version"))tt="U-Boot bootloader version";
        if(tt)gtk_widget_set_tooltip_text(x,tt);
        gtk_box_pack_start(GTK_BOX(r4),x,FALSE,FALSE,0);
    }
    /* quick uboot cmds row2: exploit + partition cmds */
    GtkWidget*r4b=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r4b,FALSE,FALSE,0);
    const char*qc2[]={"dumpSignature APP","mmc part","mmc crcall APP","authenticate APP 0","setenv partial_partition ON","mmc slcrelwrchk","dbtable 1",NULL};
    for(int i=0;qc2[i];i++){
        const char*c=qc2[i];GtkWidget*x=btn2(icon_for_cmd(c),c,NULL,NULL,NULL);
        g_object_set_data_full(G_OBJECT(x),"cmd",g_strdup(c),g_free);
        g_signal_connect(x,"clicked",G_CALLBACK(on_quick),NULL);
        char*tt=NULL;
        if(!strcmp(c,"dumpSignature APP"))tt="Dumps the SECURITY signature of the APP partition from MPOOL";
        else if(!strcmp(c,"mmc part"))tt="Lists the eMMC partitions seen by U-Boot";
        else if(!strcmp(c,"mmc crcall APP"))tt="CRC32 of the WHOLE APP partition — quick integrity check";
        else if(!strcmp(c,"authenticate APP 0"))tt="Forces RSA signature verification on APP — useful to test the auth patch";
        else if(!strcmp(c,"setenv partial_partition ON"))tt="Partial bypass: only authenticates 1 fragment/16 (runtime env, no saveenv)";
        else if(!strcmp(c,"mmc slcrelwrchk"))tt="Checks eMMC secure lifecycle/write-protect";
        else if(!strcmp(c,"dbtable 1"))tt="SCREEN FIX: rebuilds the MBOOT panel table from the current panel ini — correct image at cold boot (avoids the sleep/wake cycle)";
        if(tt)gtk_widget_set_tooltip_text(x,tt);
        gtk_box_pack_start(GTK_BOX(r4b),x,FALSE,FALSE,0);
    }
    GtkWidget*fboot=btn2("system-run","FULL BOOT","Queues the complete MBOOT-equivalent manual boot: panel_pre_init; SecureInit; readArmFw; readOptee; readKL; panel_post_init; bootKL — use ONLY when autoboot was interrupted",G_CALLBACK(on_full_boot),NULL);
    gtk_box_pack_start(GTK_BOX(r4b),fboot,FALSE,FALSE,0);
    g_oad_img=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_oad_img),"/KL_pristine.bin");gtk_entry_set_width_chars(GTK_ENTRY(g_oad_img),16);
    gtk_widget_set_tooltip_text(g_oad_img,"Kernel uImage filename inside /OAD on the TV (ext4) — e.g. /KL_pristine.bin or a patched kernel");
    gtk_box_pack_start(GTK_BOX(r4b),g_oad_img,FALSE,FALSE,0);
    g_oad_dtb=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(g_oad_dtb),"dtb (opt)");gtk_entry_set_width_chars(GTK_ENTRY(g_oad_dtb),10);
    gtk_widget_set_tooltip_text(g_oad_dtb,"Optional: custom .dtb filename inside /OAD loaded to 0x23000000 — empty = stock dtb partition. NOTE: /chosen/bootargs in the dtb is overridden by env bootargs anyway");
    gtk_box_pack_start(GTK_BOX(r4b),g_oad_dtb,FALSE,FALSE,0);
    g_oad_ba=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(g_oad_ba),"bootargs (opt)");gtk_entry_set_width_chars(GTK_ENTRY(g_oad_ba),16);
    gtk_widget_set_tooltip_text(g_oad_ba,"Optional: full custom bootargs for setenv — e.g. copy stock bootargs and change root=/init=. Empty = stock env bootargs. This is how root= reaches the kernel");
    gtk_box_pack_start(GTK_BOX(r4b),g_oad_ba,FALSE,FALSE,0);
    GtkWidget*fbo=btn2("system-run","FULL BOOT FROM OAD","Custom boot: panel/secure init + DTB + ext4load image to 0x37100000 + optional setenv bootargs + bootKL — validated pipeline, no readKL",G_CALLBACK(on_full_boot_oad),NULL);
    gtk_box_pack_start(GTK_BOX(r4b),fbo,FALSE,FALSE,0);
    GtkWidget*frb=btn2("media-playback-start","CUSTOM ROOTFS","One-click custom rootfs boot: KL_pristine.bin + validated p21 bootargs (root=mmcblk0p21 ext4 rw, init=/init, static IP .154, dropbear SSH with interactive # prompt via ttylink). Same as 'tvctl.py rootfsboot'",G_CALLBACK(on_rootfs_boot),NULL);
    gtk_box_pack_start(GTK_BOX(r4b),frb,FALSE,FALSE,0);
    GtkWidget*fgc=btn2("media-playback-start","GO CUSTOM","One-click STOCK->CUSTOM: reboots the TV, catches the U-Boot prompt (\\r spam) then auto-queues the custom rootfs boot — lands in custom OS (.154, dropbear). Same as 'tvctl.py gocustom'",G_CALLBACK(on_go_custom),NULL);
    gtk_box_pack_start(GTK_BOX(r4b),fgc,FALSE,FALSE,0);
    GtkWidget*fgs=btn2("system-shutdown","GO STOCK","One-click CUSTOM->STOCK: reboot, catch U-Boot prompt (\\r spam), run validated stock fullboot — guaranteed stock even if MBOOT autoboot stalls. Same as 'tvctl.py gostock'",G_CALLBACK(on_go_stock),NULL);
    gtk_box_pack_start(GTK_BOX(r4b),fgs,FALSE,FALSE,0);
    /* row: system control — poweroff (cold boot next time), GUI lifecycle */
    GtkWidget*rsys=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),rsys,FALSE,FALSE,0);
    GtkWidget*fpo=btn2("system-shutdown","POWER OFF","Power the TV off completely (SSH/TCP/UART) — next power-on is a COLD boot, the safe path vs the warm-reboot MBOOT panel loop. Same as 'tvctl.py poweroff'",G_CALLBACK(on_poweroff),NULL);
    gtk_box_pack_start(GTK_BOX(rsys),fpo,FALSE,FALSE,0);
    GtkWidget*frg=btn2("view-refresh","RESTART GUI","Quit and relaunch tvtool — UART auto-reconnects. Same as 'tvctl.py restartgui'",G_CALLBACK(on_restartgui),NULL);
    gtk_box_pack_start(GTK_BOX(rsys),frg,FALSE,FALSE,0);
    GtkWidget*fqu=btn2("application-exit","QUIT","Close tvtool cleanly. Same as 'tvctl.py quit'",G_CALLBACK(on_quit_app),NULL);
    gtk_box_pack_start(GTK_BOX(rsys),fqu,FALSE,FALSE,0);
    /* row2: network env */
    GtkWidget*r2=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r2,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r2),gtk_label_new("serverip"),FALSE,FALSE,0);
    g_srvip=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_srvip),"<DEVICE_IP>");gtk_entry_set_width_chars(GTK_ENTRY(g_srvip),14);gtk_box_pack_start(GTK_BOX(r2),g_srvip,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(g_srvip,"IP of THIS PC — the U-Boot TFTP server that receives the flash chunks (pclinux)");
    gtk_box_pack_start(GTK_BOX(r2),gtk_label_new("ipaddr"),FALSE,FALSE,0);
    g_ipaddr=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_ipaddr),"<DEVICE_IP>");gtk_entry_set_width_chars(GTK_ENTRY(g_ipaddr),14);gtk_box_pack_start(GTK_BOX(r2),g_ipaddr,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(g_ipaddr,"IP that U-Boot will take on the local network to reach TFTP");
    gtk_box_pack_start(GTK_BOX(r2),gtk_label_new("netmask"),FALSE,FALSE,0);
    g_netmask=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_netmask),"255.255.255.0");gtk_entry_set_width_chars(GTK_ENTRY(g_netmask),14);gtk_box_pack_start(GTK_BOX(r2),g_netmask,FALSE,FALSE,0);
    g_signal_connect(g_srvip,"changed",G_CALLBACK(entries_save),NULL);
    g_signal_connect(g_ipaddr,"changed",G_CALLBACK(entries_save),NULL);
    g_signal_connect(g_netmask,"changed",G_CALLBACK(entries_save),NULL);
    GtkWidget*eb=btn2("document-save","setenv+saveenv","Sends setenv serverip/ipaddr/netmask + saveenv to U-Boot — do once per session (reset otherwise)",G_CALLBACK(on_env_set),NULL);gtk_box_pack_start(GTK_BOX(r2),eb,FALSE,FALSE,0);
    /* row3: partition + image + flash */
    GtkWidget*r3=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r3,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r3),gtk_label_new("partition:"),FALSE,FALSE,0);
    g_part_combo=gtk_combo_box_text_new();
    for(int i=0;PARTS[i];i++)gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(g_part_combo),PARTS[i],PARTS[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(g_part_combo),0);
    gtk_widget_set_tooltip_text(g_part_combo,"Target eMMC partition — customer/cusdata/oad/APPCACHE unsigned = mods OK; APP/MSLIB/KL signed = PATCH AUTH required");
    gtk_box_pack_start(GTK_BOX(r3),g_part_combo,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r3),gtk_label_new("image:"),FALSE,FALSE,0);
    g_img_entry=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(g_img_entry),"/path/to/image.img");
    gtk_widget_set_tooltip_text(g_img_entry,"Raw partition image (.img dump or prepared file)");
    gtk_widget_set_hexpand(g_img_entry,TRUE);gtk_box_pack_start(GTK_BOX(r3),g_img_entry,TRUE,TRUE,0);
    GtkWidget*fb2=btn2("folder-open","browse","Choose the image file to flash",G_CALLBACK(on_browse),NULL);gtk_box_pack_start(GTK_BOX(r3),fb2,FALSE,FALSE,0);
    GtkWidget*pb2=btn2("package-x-generic","PREP CHUNKS","Splits the image into 32MiB chunks in /tmp/chiq_tftp/ — then 'sudo cp /tmp/chiq_tftp/* /srv/tftp/'",G_CALLBACK(on_flash_prep),NULL);gtk_box_pack_start(GTK_BOX(r3),pb2,FALSE,FALSE,0);
    GtkWidget*gb=btn2("drive-harddisk","FLASH -> eMMC","Sends the U-Boot sequence: estart + tftpboot + mmc write.p.continue per chunk — WARNING overwrites the entire partition",G_CALLBACK(on_flash_go),NULL);gtk_box_pack_start(GTK_BOX(r3),gb,FALSE,FALSE,0);
    /* row5: known presets */
    GtkWidget*r5=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r5,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r5),gtk_label_new("presets:"),FALSE,FALSE,0);
    GtkWidget*m1=btn2("drive-harddisk","MPOOL restore","Re-flash MPOOL_orig.bin (healthy secure storage) — repairs auth if store_secure_info corrupted the signatures",G_CALLBACK(on_preset_mpool),NULL);gtk_box_pack_start(GTK_BOX(r5),m1,FALSE,FALSE,0);
    GtkWidget*bm=btn2(NULL,"…","Choose a custom MPOOL image (.bin <=4MB) to flash",G_CALLBACK(on_preset_browse),NULL);g_object_set_data(G_OBJECT(bm),"part","MPOOL");gtk_box_pack_start(GTK_BOX(r5),bm,FALSE,FALSE,0);
    GtkWidget*m2=btn2("folder","customer_live.img","Flashes customer_live.img (dump with ALL our mods: SSH, apps, sinkhole) to customer",G_CALLBACK(on_preset_customer),NULL);gtk_box_pack_start(GTK_BOX(r5),m2,FALSE,FALSE,0);
    GtkWidget*bc=btn2(NULL,"…","Choose a custom customer image (.img) to flash",G_CALLBACK(on_preset_browse),NULL);g_object_set_data(G_OBJECT(bc),"part","customer");gtk_box_pack_start(GTK_BOX(r5),bc,FALSE,FALSE,0);
    GtkWidget*m3=btn2("folder","cusdata_factory","Flashes cusdata_factory.img (dataIndex_73.ini included — required after official update)",G_CALLBACK(on_preset_cusdata),NULL);gtk_box_pack_start(GTK_BOX(r5),m3,FALSE,FALSE,0);
    GtkWidget*bd=btn2(NULL,"…","Choose a custom cusdata image (.img) to flash",G_CALLBACK(on_preset_browse),NULL);g_object_set_data(G_OBJECT(bd),"part","cusdata");gtk_box_pack_start(GTK_BOX(r5),bd,FALSE,FALSE,0);
    GtkWidget*bp=btn2("package-x-generic","pkg→oad…","Choose a custom update package (e.g. build_min_pkg.py out.bin) → flash it to oad, then the 'nstar' button to run the official update",G_CALLBACK(on_preset_browse),NULL);g_object_set_data(G_OBJECT(bp),"part","oad");gtk_box_pack_start(GTK_BOX(r5),bp,FALSE,FALSE,0);
    /* row6: tftp base name + status */
    GtkWidget*r6=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r6,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r6),gtk_label_new("chunk prefix:"),FALSE,FALSE,0);
    g_tftp_entry=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_tftp_entry),"img");gtk_entry_set_width_chars(GTK_ENTRY(g_tftp_entry),16);gtk_box_pack_start(GTK_BOX(r6),g_tftp_entry,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(g_tftp_entry,"Prefix of the chunk files in /srv/tftp (e.g. img_00, img_01...)");
    g_seq_status=gtk_label_new("idle");gtk_label_set_ellipsize(GTK_LABEL(g_seq_status),PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(g_seq_status,"State of the running U-Boot sequence (flash/diff/patch)");
    gtk_widget_set_hexpand(g_seq_status,TRUE);gtk_box_pack_start(GTK_BOX(r6),g_seq_status,TRUE,TRUE,0);
    /* row7: diff flash */
    GtkWidget*r7=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(fb),r7,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(r7),gtk_label_new("diff extent:"),FALSE,FALSE,0);
    g_dif_combo=gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(g_dif_combo),"0x100000","1 MiB");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(g_dif_combo),"0x400000","4 MiB");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(g_dif_combo),"0x800000","8 MiB");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(g_dif_combo),"0x2000000","32 MiB");
    gtk_combo_box_set_active(GTK_COMBO_BOX(g_dif_combo),1);
    gtk_widget_set_tooltip_text(g_dif_combo,"Extent size for diff-flash — smaller = less data transferred but slower");
    gtk_box_pack_start(GTK_BOX(r7),g_dif_combo,FALSE,FALSE,0);
    GtkWidget*ds=btn2("system-search","SCAN diff (crc32)","Compares each image extent vs eMMC via CRC32 — will only flash what differs",G_CALLBACK(on_dif_scan),NULL);gtk_box_pack_start(GTK_BOX(r7),ds,FALSE,FALSE,0);
    GtkWidget*dg=btn2("go-next","FLASH diff blob","Writes only the differing extents via 1 TFTP blob — fast for customer/cusdata",G_CALLBACK(dif_flash_go),NULL);gtk_box_pack_start(GTK_BOX(r7),dg,FALSE,FALSE,0);
    GtkWidget*dc=btn2("process-stop","cancel","Cancels the running diff scan",G_CALLBACK(on_dif_cancel),NULL);gtk_box_pack_start(GTK_BOX(r7),dc,FALSE,FALSE,0);
    GtkWidget*ap=btn2("emblem-warning","PATCH AUTH (bypass)","EXPLOIT: runtime U-Boot patch in DRAM — Secure_doAuthentication always returns success. Bypasses RSA auth of signed partitions (APP/MSLIB...) WITHOUT touching eMMC. Lost on reboot, re-patch at each boot. Do not modify KL/armfw.",G_CALLBACK(on_auth_patch),NULL);gtk_box_pack_start(GTK_BOX(r7),ap,FALSE,FALSE,0);
    GtkWidget*apc=gtk_check_button_new_with_label("auto on prompt");
    gtk_widget_set_tooltip_text(apc,"Auto PATCH AUTH: as soon as the U-Boot prompt << MStar >># is captured (spam \\r or REBOOT+U-BOOT), the auth-bypass patch is queued automatically — once per boot. PC-side persistence: no TV modification.");
    g_signal_connect(apc,"toggled",G_CALLBACK(on_autopatch_toggled),NULL);
    gtk_box_pack_start(GTK_BOX(r7),apc,FALSE,FALSE,0);
    g_dif_status=gtk_label_new("diff: idle");gtk_label_set_ellipsize(GTK_LABEL(g_dif_status),PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(g_dif_status,"Result of the last diff scan (identical vs different extents)");
    gtk_widget_set_hexpand(g_dif_status,TRUE);gtk_box_pack_start(GTK_BOX(r7),g_dif_status,TRUE,TRUE,0);
    GtkWidget*hint=gtk_label_new("workflow: PREP CHUNKS -> sudo cp /tmp/chiq_tftp/* /srv/tftp/ -> FLASH. Live log above.");
    gtk_widget_set_tooltip_text(hint,"Tip: the custom minimal package = python3 scripts/build_min_pkg.py ChiefUpgrade_m7322_dvb.bin out.bin cusdata img — official update touching only 1 partition");
    gtk_box_pack_start(GTK_BOX(fb),hint,FALSE,FALSE,0);
    gtk_notebook_append_page(GTK_NOTEBOOK(cnb),ub,gtk_label_new("UART"));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb),cb,gtk_label_new("Console"));

    /* ===== SSH tab (dropbear :22, needs customer_live mods) ===== */
    GtkWidget*sb=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_container_set_border_width(GTK_CONTAINER(sb),6);
    GtkWidget*sbar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(sb),sbar,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(sbar),gtk_label_new("TV:"),FALSE,FALSE,0);
    g_ssh_host=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_ssh_host),TV_IP);
    gtk_widget_set_tooltip_text(g_ssh_host,"TV IP on the network (default <DEVICE_IP>)");
    gtk_widget_set_hexpand(g_ssh_host,TRUE);gtk_box_pack_start(GTK_BOX(sbar),g_ssh_host,TRUE,TRUE,0);
    gtk_box_pack_start(GTK_BOX(sbar),gtk_label_new("port:"),FALSE,FALSE,0);
    g_ssh_port=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_ssh_port),"22");gtk_entry_set_width_chars(GTK_ENTRY(g_ssh_port),5);
    gtk_widget_set_tooltip_text(g_ssh_port,"SSH port — dropbear listens on 22 (our customer_live mods)");
    gtk_box_pack_start(GTK_BOX(sbar),g_ssh_port,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(sbar),gtk_label_new("user:"),FALSE,FALSE,0);
    g_ssh_user=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_ssh_user),"root");gtk_entry_set_width_chars(GTK_ENTRY(g_ssh_user),6);
    gtk_widget_set_tooltip_text(g_ssh_user,"SSH user — root (our bind-mounted /etc/passwd gives hash '<PASSWORD>')");
    gtk_box_pack_start(GTK_BOX(sbar),g_ssh_user,FALSE,FALSE,0);
    g_signal_connect(g_ssh_host,"changed",G_CALLBACK(entries_save),NULL);
    g_signal_connect(g_ssh_port,"changed",G_CALLBACK(entries_save),NULL);
    g_signal_connect(g_ssh_user,"changed",G_CALLBACK(entries_save),NULL);
    gtk_box_pack_start(GTK_BOX(sbar),gtk_label_new("key:"),FALSE,FALSE,0);
    g_ssh_key=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_ssh_key),"~/.ssh/tv_chiq_key");
    gtk_widget_set_tooltip_text(g_ssh_key,"ed25519 private key 'chiq-tv' — matches authorized_keys in customer_live");
    gtk_widget_set_hexpand(g_ssh_key,TRUE);gtk_box_pack_start(GTK_BOX(sbar),g_ssh_key,TRUE,TRUE,0);
    GtkWidget*sconn=btn2("network-server","SSH connect","Launches a real interactive ssh session in the terminal (dropbear). Re-click kills the session and reconnects.",G_CALLBACK(on_ssh_connect),NULL);gtk_box_pack_start(GTK_BOX(sbar),sconn,FALSE,FALSE,0);
    g_ssh_status=gtk_label_new("offline");gtk_box_pack_start(GTK_BOX(sbar),g_ssh_status,FALSE,FALSE,0);
    /* row2: password fallback (sshpass) */
    GtkWidget*sbar2=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(sb),sbar2,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(sbar2),gtk_label_new("password:"),FALSE,FALSE,0);
    g_ssh_pass=gtk_entry_new();gtk_entry_set_visibility(GTK_ENTRY(g_ssh_pass),FALSE);
    gtk_widget_set_tooltip_text(g_ssh_pass,"Optional SSH password — if filled, sshpass uses it (dropbear password auth). Empty = key only");
    gtk_box_pack_start(GTK_BOX(sbar2),g_ssh_pass,FALSE,FALSE,0);
    GtkWidget*pnote=gtk_label_new("(empty = tv_chiq_key key auth)");
    gtk_widget_set_tooltip_text(pnote,"The ed25519 key takes priority; the password is only used if the server rejects the key");
    gtk_box_pack_start(GTK_BOX(sbar2),pnote,FALSE,FALSE,0);
    g_ssh_term=mk_term();
    g_signal_connect(term_of(g_ssh_term),"child-exited",G_CALLBACK(on_ssh_child_exited),NULL);
    gtk_box_pack_start(GTK_BOX(sb),g_ssh_term,TRUE,TRUE,0);
    GtkWidget*slab=gtk_label_new("dropbear :22 via /Customer/sshd — requires customer_live mods flashed (not yet redeployed).");
    gtk_widget_set_tooltip_text(slab,"The SSH server only works after restoring customer_live.img (contains dropbear + start.sh + our keys)");
    gtk_box_pack_start(GTK_BOX(sb),slab,FALSE,FALSE,0);
    gtk_notebook_append_page(GTK_NOTEBOOK(cnb),sb,gtk_label_new("SSH"));

    /* Shell tab */
    GtkWidget*tb=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_container_set_border_width(GTK_CONTAINER(tb),6);
    GtkWidget*tbar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(tb),tbar,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(tbar),gtk_label_new("TV:"),FALSE,FALSE,0);
    g_host_entry=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_host_entry),TV_IP);
    gtk_widget_set_tooltip_text(g_host_entry,"TV IP — TCP shell (bindshell :2323 / python reverse shell / any listener)");
    gtk_widget_set_hexpand(g_host_entry,TRUE);gtk_box_pack_start(GTK_BOX(tbar),g_host_entry,TRUE,TRUE,0);
    gtk_box_pack_start(GTK_BOX(tbar),gtk_label_new("port:"),FALSE,FALSE,0);
    g_port_entry=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(g_port_entry),"2323");gtk_entry_set_width_chars(GTK_ENTRY(g_port_entry),6);
    gtk_widget_set_tooltip_text(g_port_entry,"Shell port — 2323 = bindshell, 5555 = tvremote, other = python reverse shell");
    gtk_box_pack_start(GTK_BOX(tbar),g_port_entry,FALSE,FALSE,0);
    /* known service port presets */
    const char*ports[]={"2323","5555","7681","56789"};
    const char*pl[]={"shell:2323","tvremote:5555","hbbtv:7681","dial:56789"};
    const char*pt[]={"Bindshell root TCP (customer mod)","tvremote service — injection touches APM","HbbTV service","DIAL/second screen"};
    for(int i=0;i<4;i++){
        char*pv=g_strdup(ports[i]);
        GtkWidget*x=gtk_button_new_with_label(pl[i]);
        g_object_set_data_full(G_OBJECT(x),"port",pv,g_free);
        g_signal_connect(x,"clicked",G_CALLBACK(on_port_preset),NULL);
        gtk_widget_set_tooltip_text(x,pt[i]);
        gtk_box_pack_start(GTK_BOX(tbar),x,FALSE,FALSE,0);
    }
    b=btn2("network-workgroup","Connect shell","Opens a raw TCP connection to the TV shell",G_CALLBACK(on_tcp_connect),NULL);gtk_box_pack_start(GTK_BOX(tbar),b,FALSE,FALSE,0);
    g_tcp_auto=gtk_check_button_new_with_label("auto-reconnect");
    gtk_widget_set_tooltip_text(g_tcp_auto,"If the TCP shell drops, retry the connection every 10s — useful when the TV reboots or the reverse shell restarts");
    gtk_box_pack_start(GTK_BOX(tbar),g_tcp_auto,FALSE,FALSE,0);
    g_tcp_status=gtk_label_new("offline");gtk_box_pack_start(GTK_BOX(tbar),g_tcp_status,FALSE,FALSE,0);
    g_tcp_term=mk_term();g_signal_connect(term_of(g_tcp_term),"commit",G_CALLBACK(on_tcp_commit),NULL);
    gtk_box_pack_start(GTK_BOX(tb),g_tcp_term,TRUE,TRUE,0);
    gtk_notebook_append_page(GTK_NOTEBOOK(cnb),tb,gtk_label_new("Shell"));

    /* WebUI tab */
    GtkWidget*wb=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);gtk_container_set_border_width(GTK_CONTAINER(wb),8);
    GtkWidget*wbar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_pack_start(GTK_BOX(wb),wbar,FALSE,FALSE,0);
    b=btn2("network-web","Connect WebUI :3697","Connects to the MStar WebUI server on :3697 (WebSocket, mstar-webui-c2s protocol)",G_CALLBACK(on_ws_connect),NULL);gtk_box_pack_start(GTK_BOX(wbar),b,FALSE,FALSE,0);
    GtkWidget*wstat=gtk_label_new("offline");g_object_set_data(G_OBJECT(win),"wsstat",wstat);gtk_box_pack_start(GTK_BOX(wbar),wstat,FALSE,FALSE,0);
    GtkWidget*wsk=gtk_label_new("SecretKey (getSecretKey U43H7L): U43H7Lmstarmstarmstarmstarmstarmstarmstarmstarms");
    gtk_label_set_xalign(GTK_LABEL(wsk),0.0);
    gtk_widget_set_tooltip_text(wsk,"WebUI key derived from modelName: key=modelName padded to 48 chars with 'mstar' — used by Netflix_Splash, SRAF browser, WebUI TileManager");
    gtk_box_pack_start(GTK_BOX(wb),wsk,FALSE,FALSE,0);
    /* reuse g_ws_out/status via globals */
    /* getters grid */
    GtkWidget*gg=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(gg),4);gtk_grid_set_row_spacing(GTK_GRID(gg),4);
    gtk_box_pack_start(GTK_BOX(wb),gg,FALSE,FALSE,0);
    const char*gets[]={"GetApiVersion","GetNetworkInfo","GetAppList","GetSourceList","GetCurrentInputSource","GetUsbInfo","GetUIConfig","GetDtvTime",NULL};
    for(int i=0;gets[i];i++){char*nm=g_strdup(gets[i]);GtkWidget*gb=gtk_button_new_with_label(gets[i]);g_object_set_data_full(G_OBJECT(gb),"name",nm,g_free);g_signal_connect(gb,"clicked",G_CALLBACK(on_ws_send),NULL);char*tt=g_strdup_printf("WebUI API %s — sends the JSON request to the :3697 service",gets[i]);gtk_widget_set_tooltip_text(gb,tt);g_free(tt);gtk_grid_attach(GTK_GRID(gg),gb,i%4,i/4,1,1);}
    GtkWidget*arow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(wb),arow,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(arow),gtk_label_new("OpenApp:"),FALSE,FALSE,0);
    g_app_entry=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(g_app_entry),"appName");gtk_widget_set_tooltip_text(g_app_entry,"Name of the app to launch via OpenApp (e.g. YouTube, Netflix, Browser)");gtk_widget_set_hexpand(g_app_entry,TRUE);gtk_box_pack_start(GTK_BOX(arow),g_app_entry,TRUE,TRUE,0);
    b=btn2("applications-internet","Launch","Launches the app on the TV via the WebUI OpenApp API",G_CALLBACK(on_openapp),NULL);gtk_box_pack_start(GTK_BOX(arow),b,FALSE,FALSE,0);
    GtkWidget*nrow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(wb),nrow,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(nrow),gtk_label_new("NativeUI:"),FALSE,FALSE,0);
    g_uir_entry=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(g_uir_entry),"open_settings: main");gtk_widget_set_tooltip_text(g_uir_entry,"Native UI command — e.g. open_settings: main, open_from_webui: <cmd>");gtk_widget_set_hexpand(g_uir_entry,TRUE);gtk_box_pack_start(GTK_BOX(nrow),g_uir_entry,TRUE,TRUE,0);
    b=btn2("mail-send","Send","Sends OpenNativeUI to the TV's active UI scene",G_CALLBACK(on_opennative),NULL);gtk_box_pack_start(GTK_BOX(nrow),b,FALSE,FALSE,0);
    GtkWidget*srow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_box_pack_start(GTK_BOX(wb),srow,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(srow),gtk_label_new("SetInputSource:"),FALSE,FALSE,0);
    GtkWidget*se=gtk_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(se),"HDMI1/HDMI2/HDMI3/TV/AV");gtk_widget_set_tooltip_text(se,"Input source to activate on the TV");gtk_widget_set_hexpand(se,TRUE);gtk_box_pack_start(GTK_BOX(srow),se,TRUE,TRUE,0);
    b=btn2("go-next","Set","Changes the HDMI/TV source via SetInputSource",G_CALLBACK(on_src_send),NULL);g_object_set_data(G_OBJECT(b),"entry",se);gtk_box_pack_start(GTK_BOX(srow),b,FALSE,FALSE,0);
    g_ws_out=gtk_text_view_new();gtk_text_view_set_editable(GTK_TEXT_VIEW(g_ws_out),FALSE);gtk_text_view_set_monospace(GTK_TEXT_VIEW(g_ws_out),TRUE);
    GtkWidget*sw=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(sw),g_ws_out);
    gtk_box_pack_start(GTK_BOX(wb),sw,TRUE,TRUE,0);
    g_ws_status=wstat;
    gtk_notebook_append_page(GTK_NOTEBOOK(nb),wb,gtk_label_new("WebUI"));

    /* Presets tab */
    GtkWidget*pb=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);gtk_container_set_border_width(GTK_CONTAINER(pb),8);
    gtk_box_pack_start(GTK_BOX(pb),gtk_label_new("Panel variants (needs root shell, reboots TV):"),FALSE,FALSE,0);
    GtkWidget*pg=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(pg),6);gtk_grid_set_row_spacing(GTK_GRID(pg),6);gtk_box_pack_start(GTK_BOX(pb),pg,FALSE,FALSE,0);
    for(int i=0;i<8;i++){GtkWidget*x=gtk_button_new_with_label(PANELS[i].l);g_signal_connect(x,"clicked",G_CALLBACK(on_panel),GINT_TO_POINTER(PANELS[i].di));gtk_widget_set_tooltip_text(x,"Writes dataIndex_XX.ini in cusdata + reboot — changes the TV panel/model (persists)");gtk_grid_attach(GTK_GRID(pg),x,i%2,i/2,1,1);}
    gtk_box_pack_start(GTK_BOX(pb),gtk_label_new("System presets:"),FALSE,FALSE,0);
    GtkWidget*pgrid=gtk_grid_new();gtk_grid_set_column_spacing(GTK_GRID(pgrid),6);gtk_grid_set_row_spacing(GTK_GRID(pgrid),6);gtk_box_pack_start(GTK_BOX(pb),pgrid,FALSE,FALSE,0);
    for(int i=0;i<(int)(sizeof PRESETS/sizeof PRESETS[0]);i++){char*cmd=g_strdup(PRESETS[i].c);GtkWidget*x=gtk_button_new_with_label(PRESETS[i].l);g_object_set_data_full(G_OBJECT(x),"cmd",cmd,g_free);g_signal_connect(x,"clicked",G_CALLBACK(on_preset),NULL);char*tt=g_strdup_printf("Sends to the active shell: %s — the response shows in the console below",PRESETS[i].c);gtk_widget_set_tooltip_text(x,tt);g_free(tt);gtk_grid_attach(GTK_GRID(pgrid),x,i%2,i/2,1,1);}
    /* output mirror: shows UART RX live so preset results are visible here */
    GtkWidget*plab=gtk_label_new("Console output (UART RX live — same stream as the UART tab):");gtk_label_set_xalign(GTK_LABEL(plab),0.0);
    gtk_widget_set_tooltip_text(plab,"Everything the TV sends on the UART shows here live — preset commands go to the active channel and their responses come back here");
    gtk_box_pack_start(GTK_BOX(pb),plab,FALSE,FALSE,0);
    g_preset_buf=gtk_text_buffer_new(NULL);
    g_preset_view=gtk_text_view_new_with_buffer(g_preset_buf);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(g_preset_view),FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(g_preset_view),TRUE);
    gtk_widget_set_tooltip_text(g_preset_view,"Raw serial output of the TV — command responses, bootlog, errors");
    GtkWidget*psw=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(psw),g_preset_view);
    gtk_box_pack_start(GTK_BOX(pb),psw,TRUE,TRUE,0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb),pb,gtk_label_new("Presets"));

    /* Partitions tab — eMMC map: what / where / when to flash */
    GtkWidget*ptb=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);gtk_container_set_border_width(GTK_CONTAINER(ptb),8);
    GtkWidget*plab2=gtk_label_new("eMMC partition map (mmc part) — SIGNED = needs PATCH AUTH, FREE = flash anytime, NEVER = do not touch");
    gtk_label_set_xalign(GTK_LABEL(plab2),0.0);
    gtk_widget_set_tooltip_text(plab2,"Base = start sector (512B units) from mmc part. .p commands take offset in sectors relative to the partition start.");
    gtk_box_pack_start(GTK_BOX(ptb),plab2,FALSE,FALSE,0);
    const char*pmap =
"#  NAME           BASE(hex sect)  SIZE        TYPE    CONTENT / WHEN TO FLASH\n"
"-- ------------  -------------  ----------  ------  -----------------------------------------------\n"
"1  MBOOT         0x1000         3 MB        NEVER   First-stage bootloader (eMMC boot0). Signed.\n"
"2  MPOOL         0x2800         2 MB        NEVER   Secure storage: keys, auth, secure info. PATCH AUTH area.\n"
"3  MBOOTBAK      0x8000         3 MB        NEVER   MBOOT backup copy.\n"
"4  certificate   0x14000        32 MB       NEVER   TEE certificates: PlayReady, Netflix keys, HDCP.\n"
"5  customer      0x24000        150 MB      FREE    Apps, mods, FastLogo.sh, app.cfg, sshd, our tools.\n"
"                                              Flash: customer_live_mod_clean.img (mods) or official customer.img.\n"
"6  customerbackup 0x6F000       32 MB       AUTO    Automatic backup copy of customer (written by firmware).\n"
"7  brickbackup   0x7F000        32 MB       AUTO    Recovery/brick backup storage.\n"
"8  brickreserve  0x8F000        5 MB        AUTO    BrickTerminator reserve area.\n"
"9  RTPM          0x91800        1 MB        NEVER   Replay-protected monotonic storage (anti-rollback).\n"
"10 KL            0x92000        12 MB       NEVER   Linux kernel — signed + encrypted. Read via readKL/bootKL.\n"
"11 dtb           0x98000        1 MB        SIGNED  Device tree (m7322). Flashed only via full package/nstar.\n"
"12 RFS           0x98800        26 MB       SIGNED  Root filesystem (squashfs: /bin /lib /init rcS). PATCH AUTH.\n"
"13 optee         0xA5800        6 MB        NEVER   OP-TEE OS — secure world. readOptee loads it.\n"
"14 armfw         0xA8800        64 KB       NEVER   core1 coprocessor firmware (NuttX: keypad/IR/panel assist).\n"
"15 cacert        0xA8880        20 MB       SIGNED  CA certificate bundle. PATCH AUTH.\n"
"16 CONFIG        0xB2880        64 MB       SIGNED  System config: eeprom, board.ini, panel, PQ, model. PATCH AUTH.\n"
"17 APP           0xD2880        600 MB      SIGNED  Applications partition. PATCH AUTH.\n"
"18 MSLIB         0x1FE880       300 MB      SIGNED  Middleware libs: libMStarSDK, DirectFB, libmuf, input drivers. PATCH AUTH.\n"
"19 cusdata       0x294880       1.27 GiB    FREE    Panel/model/user config ext4: dataIndex_XX.ini (projectID),\n"
"                                              keypad/IR/board ini, Customer_X.ini. Flash: cusdata_factory.img.\n"
"20 APPCACHE      0x51E880       200 MB      FREE    App cache (Netflix tiles etc). Usually not flashed raw.\n"
"21 oad           0x582880       580 MB      AUTO    OTA update scratch — written by nstar/self-update only.\n"
"\n"
"SIGNED EXT4 LAYOUT: APP/MSLIB/CONFIG/cacert have a 64 KiB header before the\n"
"  ext4 fs -> fs starts at partition+0x10000, size = partition-64KiB. Flash the\n"
"  fs-only content at offset 0. Package images put the fs at offset 0 sized to\n"
"  the FULL partition -> mount EINVAL if flashed raw. Unsigned ext4\n"
"  (customer/cusdata/APPCACHE/certificate/oad/brick*) = no prefix.\n"
"\n"
"BOOT FLOW (MBOOT autoboot, compiled — NOT U-Boot bootcmd):\n"
"  panel_pre_init -> SecureInit -> readArmFw+readOptee (NuttX core1) ->\n"
"  readKL -> bootKL -> [AT][MB][jump to kernel] -> panel_post_init (backlight)\n"
"  U-Boot env bootcmd is BROKEN ('; ; ;' = secure cmds erased) -> 'boot' fails.\n"
"  Manual recovery: panel_pre_init; SecureInit; readArmFw; readOptee; readKL;\n"
"  bootKL; panel_post_init  (missing panel steps -> DirectFB/input crash)\n"
"\n"
"RECOVERY ORDER (unbrick): 1) cusdata_factory.img (dataIndex_73.ini)\n"
"  2) official customer.img  3) dbtable 1 at U-Boot (rebuild panel table)  4) reset\n"
"  Signed partitions only via PATCH AUTH or full ChiefUpgrade package (nstar).\n"
"  After crash-loops/warms resets: ALWAYS cold boot (unplug) before reflashing.\n";
    GtkWidget*ptv=gtk_text_view_new();gtk_text_view_set_editable(GTK_TEXT_VIEW(ptv),FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(ptv),TRUE);
    GtkTextBuffer*ptbfer=gtk_text_view_get_buffer(GTK_TEXT_VIEW(ptv));
    gtk_text_buffer_set_text(ptbfer,pmap,-1);
    GtkWidget*psw2=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(psw2),ptv);
    gtk_box_pack_start(GTK_BOX(ptb),psw2,TRUE,TRUE,0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb),ptb,gtk_label_new("Partitions"));

    /* cmd bar */
    GtkWidget*cbar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_box_pack_start(GTK_BOX(vbox),cbar,FALSE,FALSE,4);
    GtkWidget*rlab=gtk_label_new("cmd>");gtk_box_pack_start(GTK_BOX(cbar),rlab,FALSE,FALSE,0);
    gtk_widget_set_tooltip_text(rlab,"Command sent to the active console (UART or TCP shell)");
    g_cmd_entry=gtk_entry_new();gtk_widget_set_hexpand(g_cmd_entry,TRUE);g_signal_connect(g_cmd_entry,"activate",G_CALLBACK(on_cmd),NULL);
    gtk_widget_set_tooltip_text(g_cmd_entry,"Type a command + Enter — sent to the UART (U-Boot/shell) or the active TCP shell");
    gtk_box_pack_start(GTK_BOX(cbar),g_cmd_entry,TRUE,TRUE,0);
    b=btn2("mail-send","Send","Sends the command to the active channel",G_CALLBACK(on_cmd),NULL);gtk_box_pack_start(GTK_BOX(cbar),b,FALSE,FALSE,0);
    GtkWidget*rb1=btn2("system-shutdown","REBOOT TV","Reboots the TV — tries in order: SSH (active session) -> UART (reboot) -> WebUI OpenNativeUI poweroff (best effort)",G_CALLBACK(on_reboot_tv),NULL);gtk_box_pack_start(GTK_BOX(cbar),rb1,FALSE,FALSE,0);
    GtkWidget*rb2=btn2("system-reboot","REBOOT + U-BOOT","Reboots the TV THEN automatically enables \\r spam (~10s) to catch the U-Boot prompt << MStar >>#",G_CALLBACK(on_reboot_prompt),NULL);gtk_box_pack_start(GTK_BOX(cbar),rb2,FALSE,FALSE,0);
    GtkWidget*wlb=btn2("network-wireless","WoL","Wake-on-LAN: sends the magic packet to wake the TV from standby (~15 s) — no remote needed",G_CALLBACK(on_wol),NULL);gtk_box_pack_start(GTK_BOX(cbar),wlb,FALSE,FALSE,0);

    g_win=win;
    entries_load();
    geom_restore(win);
    gtk_widget_show_all(win);
    g_idle_add(tab_apply_idle,(gpointer)g_strdup(tab?tab:""));
    g_idle_add(vpaned_init_pos,NULL);
    ctl_server_start();   /* CLI socket also available in GUI mode */
    gtk_main();
    return 0;
}
