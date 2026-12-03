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
static void dump(unsigned char*p,int n){
    for(int i=0;i<n;i+=16){printf("%06x: ",i);for(int j=0;j<16&&i+j<n;j++)printf("%02x ",p[i+j]);printf(" |");
        for(int j=0;j<16&&i+j<n;j++){unsigned c=p[i+j];putchar(c>=32&&c<127?c:'.');}printf("|\n");}
}
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libplayready_tee.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen: %s\n",dlerror());return 1;}
    uintptr_t base=libbase(h);
    int(*Init)(void)=dlsym(h,"Oem_Hal_Initialize");
    int(*RPK)(void)=dlsym(h,"ReadPrivateKey");
    printf("Init -> %d\n",Init());
    printf("RPK -> %d\n",RPK());
    uint32_t *t=*(uint32_t**)(base+0x140d48);
    printf("table=%p [0]=%p [1]=%u\n",t,(void*)t[0],t[1]);
    /* entries array at t[0]; guess entry = ptr+size? dump raw 8KB */
    unsigned char*e=(unsigned char*)(uintptr_t)t[0];
    dump(e,2048);
    return 0;
}
