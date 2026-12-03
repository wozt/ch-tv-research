#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
static uintptr_t libbase(void*h){
    FILE*f=fopen("/proc/self/maps","r");char l[512];uintptr_t b=0;
    while(fgets(l,sizeof l,f)){if(strstr(l,"libplayready_tee")){b=strtoul(l,0,16);break;}}
    fclose(f);return b;
}
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libplayready_tee.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen: %s\n",dlerror());return 1;}
    uintptr_t base=libbase(h);
    printf("lib base=%p\n",(void*)base);
    int(*Init)(void)=dlsym(h,"Oem_Hal_Initialize");
    int(*RPK)(void)=dlsym(h,"ReadPrivateKey");
    int(*RC)(void*,void*,void*)=dlsym(h,"Oem_Hal_RegisterCount");
    int(*GPI)(void*,int,void*,int,void*)=dlsym(h,"Oem_Hal_GetPreloadedIndex");
    printf("Init=%p RPK=%p RC=%p GPI=%p\n",Init,RPK,RC,GPI);
    if(Init){int r=Init();printf("Oem_Hal_Initialize -> %d\n",r);}
    if(RPK){int r=RPK();printf("ReadPrivateKey -> %d\n",r);}
    /* dump preloaded-key table global @ base+0x140d48 */
    uint32_t **tbl=(uint32_t**)(base+0x140d48);
    printf("table ptr slot=%p -> %p\n",tbl,*tbl);
    if(*tbl){
        uint32_t*t=*tbl;
        printf("table[0]=%08x table[1](count?)=%u\n",t[0],t[1]);
        /* hexdump first 256 bytes of table struct */
        unsigned char*p=(unsigned char*)t;
        for(int i=0;i<256;i+=16){printf("%04x: ",i);for(int j=0;j<16;j++)printf("%02x ",p[i+j]);printf("\n");}
    }
    /* also dump region around table ptr target if different */
    return 0;
}
