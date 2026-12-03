// mpgdec.c - minimal MP3->PCM decoder using libmpg123 (static, soft-float)
// usage: mpgdec in.mp3 out.pcm [max_seconds]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <mpg123.h>

// glibc 2.18 armel exports __xstat64 but not stat64; compat.c references stat64
extern int __xstat64(int ver, const char *path, struct stat *buf);
int stat64(const char *path, struct stat *buf){ return __xstat64(1, path, buf); }

static unsigned int now_ms(void){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return (unsigned)ts.tv_sec*1000u + (unsigned)ts.tv_nsec/1000000u; }

int main(int argc, char **argv){
    if(argc<3){ fprintf(stderr,"usage: %s in.mp3 out.pcm [secs]\n",argv[0]); return 1; }
    unsigned int maxms = argc>3 ? (unsigned)atoi(argv[3])*1000u : 0xffffffffu;
    FILE *fi=fopen(argv[1],"rb"), *fo=fopen(argv[2],"wb");
    if(!fi||!fo){ perror("open"); return 1; }
    mpg123_handle *mh=mpg123_new(NULL,NULL);
    mpg123_format_all(mh);               // accept native format
    int err=mpg123_open_feed(mh);
    if(err!=MPG123_OK){ fprintf(stderr,"open_feed: %s\n",mpg123_plain_strerror(err)); return 1; }
    unsigned char inbuf[65536];
    long outbuf[8192*2];                  // 32-bit samples workspace
    unsigned int t0=now_ms(); size_t total=0; int done=0;
    long rate=0; int ch=0, enc=0;
    while(!done){
        size_t inlen=fread(inbuf,1,sizeof(inbuf),fi);
        if(inlen) mpg123_feed(mh,inbuf,inlen);
        for(;;){
            size_t outn=sizeof(outbuf), done2=0;
            err=mpg123_read(mh,(unsigned char*)outbuf,outn,&done2);
            outn=done2;
            if(err==MPG123_NEW_FORMAT){
                mpg123_getformat(mh,&rate,&ch,&enc);
                fprintf(stderr,"format: %ld Hz ch=%d enc=%d\n",rate,ch,enc);
                continue;
            }
            if(err==MPG123_OK){
                if(enc==MPG123_ENC_FLOAT || enc==MPG123_ENC_FLOAT_32){
                    float *f=(float*)outbuf; size_t ns=outn/4;
                    static short conv[8192*2];
                    for(size_t i=0;i<ns;i++){ float v=f[i]*32767.f; conv[i]=v>32767?32767:v<-32768?-32768:(short)v; }
                    fwrite(conv,2,ns,fo); total+=ns;
                } else if(enc==MPG123_ENC_SIGNED_32){
                    int *s=(int*)outbuf; size_t ns=outn/4;
                    static short conv[8192*2];
                    for(size_t i=0;i<ns;i++) conv[i]=(short)(s[i]>>16);
                    fwrite(conv,2,ns,fo); total+=ns;
                } else {
                    fwrite(outbuf,1,outn,fo); total+=outn/2;
                }
            } else if(err==MPG123_NEED_MORE){
                if(inlen==0) done=1;
                break;
            }
            else if(err==MPG123_DONE){ done=1; break; }
            else { fprintf(stderr,"read err %d: %s\n",err,mpg123_plain_strerror(err)); done=1; break; }
        }
        if(now_ms()-t0>maxms) break;
    }
    fclose(fi); fclose(fo);
    mpg123_close(mh); mpg123_delete(mh);
    unsigned int dt=now_ms()-t0;
    fprintf(stderr,"decoded %zu samples in %ums -> %ux realtime (rate=%ld)\n",
        total,dt, dt&&rate? (unsigned)((total*1000u)/(rate*(unsigned)dt/1000u+1)) : 0, rate);
    return 0;
}
