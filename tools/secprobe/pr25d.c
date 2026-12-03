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
    if(!h)return 1;
    uintptr_t base=libbase(h);
    int(*Init)(void)=dlsym(h,"Oem_Hal_Initialize");
    int(*RPK)(void)=dlsym(h,"ReadPrivateKey");
    Init(); RPK();
    uint32_t *t=*(uint32_t**)(base+0x140d48);
    unsigned char*e=(unsigned char*)(uintptr_t)t[0];
    /* entries may be array: t[0] points to first entry; try entry stride guesses.
       dump 16KB from e-0x100 to catch headers */
    FILE*o=fopen("/tmp/prblob2.bin","wb");
    fwrite(e-0x40,1,0x4000,o); fclose(o);
    printf("dumped %p count=%u\n",e,t[1]);
    return 0;
}
