// mfbench - profile rotating_line make_frame on target
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include "rotating_line/curve.h"
#include "rotating_line/curve.c"
#include "rotating_line/parametric.c"
#include "rotating_line/expression.c"

static double now(void){struct timeval t;gettimeofday(&t,NULL);return t.tv_sec+t.tv_usec*1e-6;}

int main(void){
    setbuf(stdout,NULL);
    ProtoConfig cfg; ProtoAnimation anim; ProtoFrame frame;
    proto_config_defaults(&cfg);
    cfg.section_count=2; cfg.rotation_speed=10.0f; cfg.line_width=2.0f;
    cfg.show_divider=true;
    cfg.sections[0]=(ProtoSection){.formula=PROTO_METROID_HORIZONTAL,.amplitude=30.0f,
        .cycles=8.0f,.phase_speed=0.2f,.stagger_delay=0.4f,.repeat_visible=true,.loop=true};
    cfg.sections[1]=(ProtoSection){.formula=PROTO_FERMAT_HORIZONTAL,.amplitude=15.0f,
        .cycles=8.0f,.phase_speed=0.2f,.stagger_delay=0.4f,.spiral_layout=1,
        .repeat_visible=true,.loop=true};
    proto_animation_init(&anim,&cfg);

    /* warm caches */
    proto_make_frame(&cfg,&anim,&frame);
    double t0=now();
    proto_make_frame(&cfg,&anim,&frame);
    printf("make_frame warm: %.1f ms\n",(now()-t0)*1000);

    /* manual shape_point timing per formula */
    for(int s=0;s<2;s++){
        const ProtoSection *sec=&cfg.sections[s];
        float start = s==0?-156.0f:0.0f, span=156.0f;
        double a=now(); int N=2049;
        float acc=0;
        for(int i=0;i<N;i++){
            float u=(float)i/(N-1);
            float base=start+u*span;
            float x,y;
            shape_point(sec,base,u,start,span,anim.time,1.0f,-1.0f,&anim,&x,&y);
            acc+=x+y;
        }
        printf("shape_point sec%d (%s): %.2f us/call acc=%g\n",s,
            proto_formula_name(sec->formula),(now()-a)*1e6/N,acc);
    }
    /* direct raw probes */
    printf("raw(1,0.1)=%g raw(1,0.25)=%g raw(1,0.5)=%g raw(1,0.75)=%g raw(1,0.9)=%g\n",
        proto_metroid_0037_raw(1,0.1f),proto_metroid_0037_raw(1,0.25f),
        proto_metroid_0037_raw(1,0.5f),proto_metroid_0037_raw(1,0.75f),
        proto_metroid_0037_raw(1,0.9f));
    printf("raw(5,0.5)=%g raw(7,0.3)=%g\n",
        proto_metroid_0037_raw(5,0.5f),proto_metroid_0037_raw(7,0.3f));
    /* replica of bipolar_value with fill counter */
    {
        static float ppos[8]={0},pneg[8]={0};
        static int fills=0;
        int N=3000; double a=now(); float acc=0;
        for(int i=0;i<N;i++){
            int tooth=i&7; float p=(i%1000)/1000.0f;
            if(tooth<0)tooth=0; if(tooth>7)tooth=7;
            p=fminf(1.0f,fmaxf(0.0f,p));
            if(p<=0.0f||p>=1.0f){acc+=0;continue;}
            if(ppos[tooth]==0.0f){
                fills++;
                float pos=0.0f,neg=0.0f; int nans=0;
                for(int k=0;k<=4096;++k){
                    const float val=proto_metroid_0037_raw(tooth,(float)k/4096.0f);
                    if(val!=val)nans++;
                    if(fills==1&&tooth==1&&(k==1024||k==2048||k==100))
                        printf("    k=%d p=%g val=%g pos_before=%g\n",k,(float)k/4096.0f,val,pos);
                    {float nv=-val; if(val>pos)pos=val; if(nv>neg)neg=nv;}
                }
                if(fills<=3)
                    printf("  fill #%d tooth=%d: pos=%g neg=%g nans=%d raw(t,0.5)=%g\n",
                        fills,tooth,pos,neg,nans,proto_metroid_0037_raw(tooth,0.5f));
                pneg[tooth]=fmaxf(neg,1.0e-6f);
                ppos[tooth]=fmaxf(pos,1.0e-6f);
                if(fills<=3)printf("  -> ppos[%d]=%g pneg=%g\n",tooth,ppos[tooth],pneg[tooth]);
            }
            const float v=proto_metroid_0037_raw(tooth,p);
            acc+= v>=0.0f ? v/ppos[tooth] : v/pneg[tooth];
        }
        printf("replica: %.1f ms fills=%d acc=%g ppos0=%g ppos7=%g\n",
            (now()-a)*1000,fills,acc,ppos[0],ppos[7]);
    }
    /* sub-function timing inside METROID branch */
    {
        double a=now(); float acc=0; int N=3000;
        for(int i=0;i<N;i++){acc+=proto_metroid_bipolar_value(i&7,(i%1000)/1000.0f);}
        printf("bipolar_value: %.3f us/call acc=%g\n",(now()-a)*1e6/N,acc);
        a=now(); acc=0;
        for(int i=0;i<N;i++){acc+=proto_metroid_0037_raw(i&7,(i%1000)/1000.0f);}
        printf("0037_raw: %.3f us/call acc=%g\n",(now()-a)*1e6/N,acc);
        a=now(); acc=0;
        for(int i=0;i<N;i++){acc+=proto_fermat_offset_progress(anim.time,0.2f,i&7,0.4f);}
        printf("offset_progress: %.3f us/call acc=%g\n",(now()-a)*1e6/N,acc);
        a=now(); acc=0; float mix=0;
        for(int i=0;i<N;i++){acc+=proto_visual_burst(&anim,false,i&7,&mix);}
        printf("visual_burst: %.3f us/call acc=%g mix=%g\n",(now()-a)*1e6/N,acc,mix);
    }
    /* frame content probe */
    printf("x[0]=%g x[512]=%g x[1024]=%g x[1536]=%g x[2048]=%g\n",
        frame.x_coords[0],frame.x_coords[512],frame.x_coords[1024],
        frame.x_coords[1536],frame.x_coords[2048]);
    printf("y[0]=%g y[512]=%g y[1024]=%g y[1536]=%g y[2048]=%g par=%d cos=%g sin=%g\n",
        frame.offsets[0],frame.offsets[512],frame.offsets[1024],
        frame.offsets[1536],frame.offsets[2048],frame.parametric,
        frame.cos_angle,frame.sin_angle);
    /* parametric_prepare alone */
    t0=now(); proto_parametric_prepare(&frame);
    printf("parametric_prepare: %.1f ms\n",(now()-t0)*1000);
    /* crossing stats */
    int mx=0,tot=0; for(int c=0;c<PROTO_CROSS_COLS;c++){if(frame.cross_count[c]>mx)mx=frame.cross_count[c];tot+=frame.cross_count[c];}
    printf("cross: max=%d total=%d\n",mx,tot);
    return 0;
}
