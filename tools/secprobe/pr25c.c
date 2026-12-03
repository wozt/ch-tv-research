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
    /* find entropy blob: scan for first long run of non-zero/non-ascii after path */
    /* dump 0x400 bytes to file */
    FILE*o=fopen("/tmp/prblob.bin","wb");
    fwrite(e,1,0x800,o); fclose(o);
    printf("dumped table entries base %p -> /tmp/prblob.bin (t[1]=%u)\n",e,t[1]);
    /* also try dumping each of 22 entries if array-of-ptrs */
    return 0;
}
