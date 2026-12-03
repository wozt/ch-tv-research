// dfbmode - probe DirectFB video modes / screen outputs on CHiQ U43H7L
#include <stdio.h>
#include <string.h>
#include <directfb.h>

static DFBEnumerationResult cbmode(int w,int h,int bpp,void*d){
    printf("  mode %dx%d@%dbpp\n",w,h,bpp);return DFENUM_OK;
}
static DFBEnumerationResult cbscreen(DFBScreenID id,DFBScreenDescription desc,void*d){
    printf("screen id=%d\n",id);return DFENUM_OK;
}

int main(int argc,char**argv){
    DFBResult ret;
    IDirectFB *dfb=NULL;
    ret=DirectFBInit(&argc,(char***)&argv);
    if(ret){fprintf(stderr,"init: %s\n",DirectFBErrorString(ret));return 1;}
    ret=DirectFBCreate(&dfb);
    if(ret){fprintf(stderr,"create: %s\n",DirectFBErrorString(ret));return 1;}

    printf("== video modes ==\n");fflush(stdout);
    dfb->EnumVideoModes(dfb,cbmode,NULL);

    printf("== screens ==\n");fflush(stdout);
    dfb->EnumScreens(dfb,cbscreen,NULL);

    /* try screen 0 outputs */
    IDirectFBScreen *scr=NULL;
    ret=dfb->GetScreen(dfb,0,&scr);
    printf("GetScreen(0)=%s scr=%p\n",DirectFBErrorString(ret),(void*)scr);fflush(stdout);
    if(scr){
        DFBScreenDescription sd;memset(&sd,0,sizeof sd);
        scr->GetDescription(scr,&sd);
        printf("screen desc: %s outputs?\n",sd.name);
        DFBScreenOutputDescription outs[8];memset(outs,0,sizeof outs);
        ret=scr->GetOutputDescriptions(scr,outs);
        printf("GetOutputDescriptions=%s\n",DirectFBErrorString(ret));
        for(int i=0;i<8;i++){
            if(!outs[i].name[0])break;
            printf(" out%d '%s' caps=0x%x conn=0x%x sig=0x%x res=0x%x\n",
                i,outs[i].name,outs[i].caps,outs[i].all_connectors,
                outs[i].all_signals,outs[i].all_resolutions);
            DFBScreenOutputConfig cfg;memset(&cfg,0,sizeof cfg);
            ret=scr->GetOutputConfiguration(scr,i,&cfg);
            printf("   GetOutputConfiguration=%s flags=0x%x res=%d sig=0x%x conn=0x%x\n",
                DirectFBErrorString(ret),cfg.flags,cfg.resolution,cfg.out_signals,cfg.out_connectors);
        }
        scr->Release(scr);
    }
    dfb->Release(dfb);
    return 0;
}
