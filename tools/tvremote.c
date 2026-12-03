// tvremote - mini web server :5555 for CHiQ TV
// Serves remote-control page + JSON API proxying WebUIService WS via tvws
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
#include <stdarg.h>

static int cli_fd;
static void die(const char*m){perror(m);exit(1);}
static void outs(const char*s){write(1,s,strlen(s));}

// read HTTP request headers (until \r\n\r\n), return length; body follows
static int read_req(char*buf,int cap){
    int n=0;
    while(n<cap-1){
        char c; int r=read(cli_fd,&c,1);
        if(r<=0) return n;
        buf[n++]=c;
        if(n>=4 && !memcmp(buf+n-4,"\r\n\r\n",4)) break;
    }
    buf[n]=0; return n;
}

// run an arbitrary command, capture stdout (bounded)
static int run_cmd(char*const argv[],char*out,int cap){
    int p[2]; if(pipe(p)<0) return -1;
    pid_t pid=fork();
    if(pid==0){
        dup2(p[1],1); dup2(p[1],2); close(p[0]); close(p[1]);
        execv(argv[0],argv);
        _exit(127);
    }
    close(p[1]);
    int n=0,r; char tmp[512];
    while(n<cap-1 && (r=read(p[0],tmp,sizeof(tmp)))>0){
        if(n+r>cap-1) r=cap-1-n;
        memcpy(out+n,tmp,r); n+=r;
    }
    out[n]=0; close(p[0]);
    int st; waitpid(pid,&st,0);
    return n;
}

// run tvinput with args, capture output
static int run_tvinput(int nargs,char*args[],char*out,int cap){
    char *argv[32]; argv[0]=(char*)"/Customer/tvinput";
    for(int i=0;i<nargs&&i<30;i++) argv[i+1]=args[i];
    argv[nargs+1]=NULL;
    return run_cmd(argv,out,cap);
}

// run tvws with a JSON command, capture stdout (bounded)
// Always registers the session first (server requires it).
static int run_tvws(const char*json,char*out,int cap){
    int p[2]; if(pipe(p)<0) return -1;
    pid_t pid=fork();
    if(pid==0){
        dup2(p[1],1); close(p[0]); close(p[1]);
        execl("/Customer/tvws","tvws",
              "{\"sn\":0,\"name\":\"RegisterSessionOwner\",\"args\":{\"url\":\"file:///index.html\"}}",
              json,(char*)0);
        _exit(127);
    }
    close(p[1]);
    int n=0,r; char tmp[512];
    while(n<cap-1 && (r=read(p[0],tmp,sizeof(tmp)))>0){
        if(n+r>cap-1) r=cap-1-n;
        memcpy(out+n,tmp,r); n+=r;
    }
    out[n]=0; close(p[0]);
    int st; waitpid(pid,&st,0);
    return n;
}

static void send_hdr(int code,const char*ctype,int len){
    char h[256];
    int n=snprintf(h,sizeof(h),
      "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
      code, code==200?"OK":code==404?"Not Found":"Err", ctype, len);
    write(cli_fd,h,n);
}
static void respond(const char*ctype,const char*body){
    send_hdr(200,ctype,strlen(body)); write(cli_fd,body,strlen(body));
}
static void send_file(const char*path,const char*ctype){
    FILE*f=fopen(path,"rb");
    if(!f){send_hdr(404,"text/plain",9);write(cli_fd,"not found",9);return;}
    fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);
    char h[256];int n=snprintf(h,sizeof(h),
      "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
      ctype,sz);
    write(cli_fd,h,n);
    char buf[65536];size_t r;
    while((r=fread(buf,1,sizeof(buf),f))>0) write(cli_fd,buf,r);
    fclose(f);
}
static void respondf(const char*ctype,const char*fmt,...){
    char b[8192]; va_list ap; va_start(ap,fmt);
    int n=vsnprintf(b,sizeof(b),fmt,ap); va_end(ap);
    send_hdr(200,ctype,n); write(cli_fd,b,n);
}

static const char*HTML =
"<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
"<title>TV Remote</title><style>"
"*{box-sizing:border-box;margin:0}body{background:#111;color:#eee;font-family:sans-serif;max-width:900px;margin:auto;padding:12px}"
"h1{font-size:20px;margin-bottom:10px}.grid{display:grid;grid-template-columns:repeat(3,80px);gap:8px;justify-content:center}"
"button{background:#222;border:1px solid #444;color:#eee;padding:14px 0;font-size:18px;border-radius:8px;cursor:pointer}"
"button:active{background:#0af}.row{display:flex;gap:8px;justify-content:center;margin:8px 0;flex-wrap:wrap}"
".dpad{display:grid;grid-template-columns:repeat(3,80px);grid-template-rows:repeat(3,80px);gap:8px}"
".dpad button{grid-area:auto}.up{grid-area:1/2}.left{grid-area:2/1}.ok{grid-area:2/2;background:#063}.right{grid-area:2/3}.down{grid-area:3/2}"
".num button{width:56px;height:48px;font-size:20px}.src{background:#222;border:1px solid #4a4;border-radius:8px;padding:10px;margin:10px 0}"
".src button{margin:4px}.tab{display:flex;gap:4px;margin-bottom:10px}.tab button{padding:8px 18px;font-size:14px}"
".tab button.on{background:#0af;color:#000}#log{background:#000;border:1px solid #333;padding:8px;height:200px;overflow:auto;font-family:monospace;font-size:12px;white-space:pre-wrap}"
"input,select{background:#222;color:#eee;border:1px solid #444;padding:8px;width:70%;font-family:monospace}"
".api button{padding:8px 14px;margin:4px}#status{color:#8f8;font-size:13px;margin:6px 0}"
"</style></head><body>"
"<h1>CHiQ TV Remote <span id=status></span></h1>"
"<div class=tab><button id=t1 class=on onclick=tab(1)>Remote</button><button id=t2 onclick=tab(2)>API</button></div>"
"<div id=p1>"
"<div class=dpad>"
"<button class=up onclick=K('up')>&#9650;</button><button class=left onclick=K('left')>&#9664;</button>"
"<button class=ok onclick=K('ok')>OK</button><button class=right onclick=K('right')>&#9654;</button>"
"<button class=down onclick=K('down')>&#9660;</button></div>"
"<div class=row><button onclick=K('back')>Back</button><button onclick=K('home')>Home</button><button onclick=K('menu')>Menu</button><button onclick=K('exit')>Exit</button></div>"
"<div class=row><button onclick=K('source')>Source</button><button onclick=K('info')>Info</button><button onclick=K('eject')>Eject</button><button onclick=K('settings')>Settings</button></div>"
"<div class=row><button onclick=CH('+')>CH +</button><button onclick=VOL('+')>Vol +</button><button onclick=VOL('-')>Vol -</button><button onclick=CH('-')>CH -</button><button onclick=K('mute')>Mute</button></div>"
"<div class=row num><button onclick=K('1')>1</button><button onclick=K('2')>2</button><button onclick=K('3')>3</button><button onclick=K('4')>4</button><button onclick=K('5')>5</button><button onclick=K('6')>6</button><button onclick=K('7')>7</button><button onclick=K('8')>8</button><button onclick=K('9')>9</button><button onclick=K('0')>0</button></div>"
"<div class=src id=srcs>Sources: <i>loading...</i></div>"
"<div style='margin-top:12px'><b>Touch pad</b> (tap to inject, coords 0-1920x0-1080)</div>"
"<div id=pad style='width:100%;height:180px;background:#181818;border:1px solid #444;border-radius:8px;position:relative;cursor:crosshair;margin-top:6px'>"
"<div id=paddot style='position:absolute;width:14px;height:14px;background:#0af;border-radius:50%;display:none;pointer-events:none'></div></div>"
"<div style='font-size:12px;color:#888;margin-top:4px'>Last: <span id=lasttap>none</span> — <a href='#' onclick='document.getElementById(\"padapp\").style.display=\"inline\"'>target app</a> <input id=padapp placeholder='app name (empty=all)' size=14></div>"
"</div>"
"<div id=p2 style=display:none>"
"<div class=api>"
"<div>Command: <input id=cmd placeholder='{\"name\":\"GetUIConfig\",\"args\":null}'><button onclick=sendCmd()>Send</button></div>"
"<div>App: <input id=app placeholder='HomePortal'><button onclick=openApp()>OpenApp</button></div>"
"<div>Source idx: <input id=sidx size=3 placeholder='0'><button onclick=setSrc()>SetInputSource</button></div>"
"<div><button onclick=snap()>Screenshot (PPM)</button> <span id=snapst></span></div>"
"</div><div id=log></div>"
"</div><script>"
"function tab(n){document.getElementById('p1').style.display=n==1?'':'none';document.getElementById('p2').style.display=n==2?'':'none';document.getElementById('t1').className=n==1?'on':'';document.getElementById('t2').className=n==2?'on':'';}"
"function lg(s){var l=document.getElementById('log');l.innerHTML+=s+'\\n';l.scrollTop=l.scrollHeight;}"
"function api(u){fetch(u).then(r=>r.text()).then(t=>{lg('>> '+u+'\\n'+t);document.getElementById('status').textContent='ok';}).catch(e=>{lg('ERR '+u+' '+e);document.getElementById('status').textContent='err';});}"
"function K(k){api('/api/key?k='+k);document.getElementById('status').textContent='sent '+k;}"
"function CH(d){api('/api/key?k=ch'+d);}function VOL(d){api('/api/key?k=vol'+d);}"
"function sendCmd(){var c=document.getElementById('cmd').value;api('/api/ws?c='+encodeURIComponent(c));}"
"function openApp(){api('/api/app?name='+encodeURIComponent(document.getElementById('app').value));}"
"function setSrc(){api('/api/src?i='+document.getElementById('sidx').value);}"
"var SRCS=[];fetch('/api/sources').then(r=>r.json()).then(d=>{SRCS=d.sources||[];var s=document.getElementById('srcs');s.innerHTML='Sources: ';SRCS.forEach((x,i)=>{var b=document.createElement('button');b.textContent=x;b.onclick=()=>setSrcIdx(i);s.appendChild(b);});});"
"function setSrcIdx(i){api('/api/src?i='+encodeURIComponent(SRCS[i]||i));document.getElementById('sidx').value=i;}"
"function snap(){document.getElementById('snapst').textContent='capturing...';"
"fetch('/api/snap').then(r=>{if(!r.ok)throw new Error('http '+r.status);return r.blob();}).then(b=>{"
"var u=URL.createObjectURL(b);var a=document.createElement('a');a.href=u;a.download='screen.ppm';a.click();"
"URL.revokeObjectURL(u);document.getElementById('snapst').textContent='saved screen.ppm';})"
".catch(e=>{document.getElementById('snapst').textContent='ERR '+e;});}"
"var pad=document.getElementById('pad'),dot=document.getElementById('paddot');"
"pad.addEventListener('click',function(e){var r=pad.getBoundingClientRect();"
"var x=Math.round((e.clientX-r.left)/r.width*1920),y=Math.round((e.clientY-r.top)/r.height*1080);"
"var app=document.getElementById('padapp').value;"
"api('/api/touch?x='+x+'&y='+y+(app?'&app='+encodeURIComponent(app):''));"
"dot.style.left=(e.clientX-r.left-7)+'px';dot.style.top=(e.clientY-r.top-7)+'px';dot.style.display='block';"
"document.getElementById('lasttap').textContent=x+','+y;setTimeout(function(){dot.style.display='none'},600);});"
"</script></body></html>";

static void urldec(char*s){
    char*o=s; for(char*p=s;*p;p++){
        if(*p=='%'&&p[1]&&p[2]){int h;sscanf(p+1,"%2x",&h);*o++=h;p+=2;}
        else if(*p=='+')*o++=' ';
        else *o++=*p;
    } *o=0;
}
static void handle_api(const char*path,char*qs){
    char key[256]={0},val[1024]={0};
    if(qs){
        char*p=qs; while(*p&&*p!='&'){ if(*p=='='){*p=0;p++;strncpy(val,p,sizeof(val)-1);break;} p++; }
        strncpy(key,qs,sizeof(key)-1);
    }
    char resp[8192];
    if(!strcmp(path,"/api/ws")){
        // val = urlencoded json; decode %XX and +
        char dec[2048]; int j=0;
        for(char*p=val;*p&&j<2047;p++){
            if(*p=='%'&&p[1]&&p[2]){int h;sscanf(p+1,"%2x",&h);dec[j++]=h;p+=2;}
            else if(*p=='+')dec[j++]=' ';
            else dec[j++]=*p;
        } dec[j]=0;
        // ensure it's a ws command json; default wrap
        char cmd[2200]; snprintf(cmd,sizeof(cmd),"%s",dec[0]=='{'?dec:dec);
        int n=run_tvws(cmd,resp,sizeof(resp)-200);
        respondf("application/json","{\"ok\":%s,\"raw\":\"%s\"}",n>0?"true":"false",resp);
        return;
    }
    if(!strcmp(path,"/api/app")){
        char an[256]; strncpy(an,val,sizeof(an)-1); an[sizeof(an)-1]=0; urldec(an);
        char j[1200]; snprintf(j,sizeof(j),"{\"sn\":1,\"name\":\"OpenApp\",\"args\":{\"appName\":\"%s\",\"deepLink\":\"\"}}",an);
        int n=run_tvws(j,resp,sizeof(resp)-200);
        respondf("application/json","{\"ok\":%s,\"raw\":\"%s\"}",n>0?"true":"false",resp);
        return;
    }
    if(!strcmp(path,"/api/src")){
        char src[256]; strncpy(src,val,sizeof(src)-1); src[sizeof(src)-1]=0; urldec(src);
        // if numeric index, resolve via GetSourceList
        int isnum=1; for(char*p=src;*p;p++) if(*p<'0'||*p>'9'){isnum=0;break;}
        if(isnum && src[0]){
            char list[8192]; run_tvws("{\"sn\":1,\"name\":\"GetSourceList\",\"args\":null}",list,sizeof(list)-1);
            char*sp=strstr(list,"\"sourceList\"");
            if(sp){ sp=strchr(sp,'['); if(sp){ sp++; int idx=atoi(src); int cur=-1;
                for(char*p=sp;*p&&*p!=']';p++){
                    if(*p=='\"'){ cur++; char name[128]; int k=0; p++;
                        while(*p&&*p!='\"'&&k<127) name[k++]=*p++;
                        name[k]=0;
                        if(cur==idx){ strncpy(src,name,sizeof(src)-1); break; }
                    }
                }
            }}
        }
        char j[1200]; snprintf(j,sizeof(j),"{\"sn\":1,\"name\":\"SetInputSource\",\"args\":{\"inputSource\":\"%s\"}}",src);
        int n=run_tvws(j,resp,sizeof(resp)-200);
        respondf("application/json","{\"ok\":%s,\"src\":\"%s\",\"raw\":\"%s\"}",n>0?"true":"false",src,resp);
        return;
    }
    if(!strcmp(path,"/api/sources")){
        char list[8192]; int n=run_tvws("{\"sn\":1,\"name\":\"GetSourceList\",\"args\":null}",list,sizeof(list)-1);
        // extract sourceList names into JSON array
        char names[4096]; int k=0; names[k++]='[';
        char*sp=strstr(list,"\"sourceList\"");
        if(sp){ sp=strchr(sp,'['); if(sp){ sp++; int first=1;
            for(char*p=sp;*p&&*p!=']';p++){
                if(*p=='\"'){ char nm[128]; int m=0; p++;
                    while(*p&&*p!='\"'&&m<127) nm[m++]=*p++;
                    nm[m]=0;
                    if(!first)names[k++]=','; first=0;
                    names[k++]='\"'; for(int q=0;nm[q]&&k<4000;q++) names[k++]=nm[q]; names[k++]='\"';
                }
            }
        }}
        names[k++]=']'; names[k]=0;
        respondf("application/json","{\"sources\":%s}",names);
        return;
    }
    if(!strcmp(path,"/api/key")){
        // map friendly key names to tvinput key events.
        // type/key_code/key_id/key_symbol are best-effort DFB values - tune live.
        struct {const char*n;long t,kc,kid,ks;} K[] = {
            {"up",1,103,1,0xFF52},{"down",1,108,1,0xFF54},
            {"left",1,105,1,0xFF51},{"right",1,106,1,0xFF53},
            {"ok",1,28,1,0xFF0D},{"back",1,158,1,0xFF08},
            {"home",1,102,1,0xFF50},{"menu",1,139,1,0xFF67},
            {"exit",1,174,1,0xFF61},{"vol+",1,115,1,0xFFAF},
            {"vol-",1,114,1,0xFFAE},{"mute",1,113,1,0xFFB0},
            {"ch+",1,402,1,0xFF00},{"ch-",1,403,1,0xFF00},
            {"1",1,2,1,'1'},{"2",1,3,1,'2'},{"3",1,4,1,'3'},
            {"4",1,5,1,'4'},{"5",1,6,1,'5'},{"6",1,7,1,'6'},
            {"7",1,8,1,'7'},{"8",1,9,1,'8'},{"9",1,10,1,'9'},
            {"0",1,11,1,'0'},
            {NULL,0,0,0,0}
        };
        char kn[64]; strncpy(kn,val,sizeof(kn)-1); kn[63]=0; urldec(kn);
        // support vol+/ch+ style aliases already in K
        for(int i=0;K[i].n;i++){
            if(!strcmp(K[i].n,kn)){
                char a1[16],a2[16],a3[16],a4[16];
                snprintf(a1,16,"%ld",K[i].t);snprintf(a2,16,"%ld",K[i].kc);
                snprintf(a3,16,"%ld",K[i].kid);snprintf(a4,16,"%ld",K[i].ks);
                char *av[]={a1,a2,a3,a4,NULL};
                int n=run_tvinput(4,av,resp,sizeof(resp)-200);
                respondf("application/json","{\"ok\":%s,\"key\":\"%s\",\"raw\":\"%s\"}",n>0?"true":"false",kn,resp);
                return;
            }
        }
        respondf("application/json","{\"ok\":false,\"key\":\"%s\",\"msg\":\"unknown key\"}",kn);
        return;
    }
    if(!strcmp(path,"/api/touch")){
        // /api/touch?x=NNN&y=NNN&app=NAME  (type defaults to 15, tune live)
        long x=0,y=0,type=15; char app[64]="";
        // rebuild full query: key=<val> (qs was split at first '=')
        char full[1200]; snprintf(full,sizeof(full),"%s=%s",key,val);
        char *s=full;
        while(*s){
            char *eq=strchr(s,'='); if(!eq)break;
            *eq=0; char *amp=strchr(eq+1,'&'); if(amp)*amp=0;
            if(!strcmp(s,"x"))x=atol(eq+1);
            else if(!strcmp(s,"y"))y=atol(eq+1);
            else if(!strcmp(s,"type"))type=atol(eq+1);
            else if(!strcmp(s,"app")){strncpy(app,eq+1,sizeof(app)-1);}
            if(!amp)break; s=amp+1;
        }
        char a1[16],a2[16],a3[16];
        snprintf(a1,16,"%ld",type);snprintf(a2,16,"%ld",x);snprintf(a3,16,"%ld",y);
        int n;
        if(app[0]){
            char *av[]={"touch",a1,a2,a3,NULL};
            // build argv manually for app form: tvinput app NAME touch ...
            char *full[]={"/Customer/tvinput","app",app,"touch",a1,a2,a3,NULL};
            n=run_cmd(full,resp,sizeof(resp)-200);
        } else {
            char *av[]={"touch",a1,a2,a3,NULL};
            n=run_tvinput(4,av,resp,sizeof(resp)-200);
        }
        respondf("application/json","{\"ok\":%s,\"x\":%ld,\"y\":%ld,\"raw\":\"%s\"}",n>0?"true":"false",x,y,resp);
        return;
    }
    if(!strcmp(path,"/api/snap")){
        // run tvsnap -> /tmp/screen.ppm, then stream it back as binary
        char *av[]={"/Customer/tvsnap","/tmp/screen.ppm",NULL};
        char tmp[256]; run_cmd(av,tmp,sizeof(tmp));
        send_file("/tmp/screen.ppm","image/x-portable-pixmap");
        return;
    }
    if(!strcmp(path,"/api/inject")){
        // raw passthrough: /api/inject?c=<urlencoded tvinput args>
        char dec[1024]; int j=0;
        for(char*p=val;*p&&j<1023;p++){
            if(*p=='%'&&p[1]&&p[2]){int h;sscanf(p+1,"%2x",&h);dec[j++]=h;p+=2;}
            else if(*p=='+')dec[j++]=' ';
            else dec[j++]=*p;
        } dec[j]=0;
        char *av[16]; int n=0;
        for(char*p=strtok(dec," ");p&&n<15;p=strtok(NULL," "))av[n++]=p;
        av[n]=NULL;
        int r=run_tvinput(n,av,resp,sizeof(resp)-200);
        respondf("application/json","{\"ok\":%s,\"raw\":\"%s\"}",r>0?"true":"false",resp);
        return;
    }
    if(!strcmp(path,"/api/info")){
        int n=run_tvws("{\"sn\":1,\"name\":\"GetCurrentInputSource\",\"args\":null}",resp,sizeof(resp)-200);
        respondf("application/json","{\"raw\":\"%s\"}",resp);
        return;
    }
    send_hdr(404,"text/plain",9); write(cli_fd,"not found",9);
}

int main(){
    signal(SIGCHLD,SIG_IGN);
    int s=socket(AF_INET,SOCK_STREAM,0); if(s<0)die("socket");
    int one=1; setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
    struct sockaddr_in a; memset(&a,0,sizeof(a));
    a.sin_family=AF_INET; a.sin_port=htons(5555); a.sin_addr.s_addr=INADDR_ANY;
    if(bind(s,(void*)&a,sizeof(a))<0)die("bind");
    if(listen(s,8)<0)die("listen");
    outs("tvremote :5555\n");
    for(;;){
        cli_fd=accept(s,NULL,NULL); if(cli_fd<0)continue;
        char req[8192]; int n=read_req(req,sizeof(req)-1);
        if(n<=0){close(cli_fd);continue;}
        char method[8]={0},uri[2048]={0};
        sscanf(req,"%7s %2047s",method,uri);
        // strip query for file match
        char path[2048]; strncpy(path,uri,sizeof(path)-1); path[sizeof(path)-1]=0;
        char*qq=strchr(path,'?'); char*query=qq?qq+1:NULL; if(qq)*qq=0;
        if(!strncmp(path,"/api/",5)){ handle_api(path,query); }
        else if(!strcmp(path,"/")||!strcmp(path,"/index.html")){
            respond("text/html",HTML);
        } else { send_hdr(404,"text/plain",9); write(cli_fd,"not found",9); }
        close(cli_fd);
    }
    return 0;
}
