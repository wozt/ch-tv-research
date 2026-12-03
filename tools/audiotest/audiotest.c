// audiotest - minimal ALSA playback probe for CHiQ U43H7L
// Plays a sine beep through ALSA. Usage:
//   audiotest [card] [device] [freq_hz] [seconds] [rate]
//   audiotest            -> tries "default", then hw:1,0 hw:0,0 hw:2,0
// Build: see tools/audiotest/build.sh (soft-float like dfbtest)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <alsa/asoundlib.h>

static int play(const char*pcmname,int freq,int secs,int rate){
    snd_pcm_t*pcm=NULL;
    fprintf(stderr,"try %s\n",pcmname);
    int err=snd_pcm_open(&pcm,pcmname,SND_PCM_STREAM_PLAYBACK,0);
    fprintf(stderr,"open -> %d\n",err);
    if(err<0){fprintf(stderr,"open %s: %s\n",pcmname,snd_strerror(err));return -1;}
    snd_pcm_hw_params_t*hp;snd_pcm_hw_params_malloc(&hp);
    snd_pcm_hw_params_any(pcm,hp);
    snd_pcm_hw_params_set_access(pcm,hp,SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(pcm,hp,SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(pcm,hp,2);
    snd_pcm_hw_params_set_rate_near(pcm,hp,(unsigned*)&rate,0);
    snd_pcm_hw_params_set_period_size_near(pcm,hp,(snd_pcm_uframes_t[]){512},0);
    snd_pcm_hw_params_set_buffer_size_near(pcm,hp,(snd_pcm_uframes_t[]){2048});
    err=snd_pcm_hw_params(pcm,hp);
    if(err<0){fprintf(stderr,"hwparams %s: %s\n",pcmname,snd_strerror(err));
        snd_pcm_hw_params_free(hp);snd_pcm_close(pcm);return -1;}
    snd_pcm_uframes_t frames=0;
    snd_pcm_hw_params_get_buffer_size(hp,&frames);
    unsigned int realrate=0;
    snd_pcm_hw_params_get_rate(hp,&realrate,NULL);
    snd_pcm_hw_params_free(hp);
    printf("%s: rate=%d frames=%lu\n",pcmname,realrate,(unsigned long)frames);
    short*buf=malloc(frames*2*sizeof(short));
    double phase=0.0;
    long total=(long)rate*secs,done=0;
    while(done<total){
        snd_pcm_uframes_t n=frames;
        if(n>(snd_pcm_uframes_t)(total-done))n=total-done;
        for(snd_pcm_uframes_t i=0;i<n;i++){
            phase+=2.0*M_PI*freq/rate;
            short v=(short)(sin(phase)*12000.0);
            buf[i*2]=v;buf[i*2+1]=v;
        }
        err=snd_pcm_writei(pcm,buf,n);
        if(err<0){fprintf(stderr,"writei: %s\n",snd_strerror(err));
            snd_pcm_prepare(pcm);continue;}
        done+=err;
    }
    snd_pcm_drain(pcm);
    free(buf);snd_pcm_close(pcm);
    return 0;
}

int main(int argc,char**argv){
    setbuf(stdout,NULL);
    fprintf(stderr,"audiotest start\n");
    if(argc==1){
        const char*trylist[]={"default","hw:1,0","hw:0,0","hw:2,0","plughw:1,0",NULL};
        int ok=0;
        for(int i=0;trylist[i];i++)
            if(play(trylist[i],880,1,48000)==0){ok=1;break;}
        return ok?0:1;
    }
    const char*pcm=argv[1];
    int freq=argc>2?atoi(argv[2]):880;
    int secs=argc>3?atoi(argv[3]):1;
    int rate=argc>4?atoi(argv[4]):48000;
    fprintf(stderr,"parsed pcm=%s freq=%d secs=%d rate=%d\n",pcm,freq,secs,rate);
    return play(pcm,freq,secs,rate)==0?0:1;
}
