#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <sys/mman.h>
static int ent(unsigned char*b,int n){
    /* crude entropy: count distinct bytes */
    int c[256]={0},d=0; for(int i=0;i<n;i++)if(!c[b[i]]++)d++;
    return d;
}
static void scan(const char*tag){
    FILE*f=fopen("/proc/self/maps","r");char l[512];
    int idx=0;
    while(fgets(l,sizeof l,f)){
        unsigned long s,e;char perm[8],path[256]="";
        sscanf(l,"%lx-%lx %4s %*s %*s %*s %255[^\n]",&s,&e,perm,path);
        if(!strstr(perm,"rw"))continue;
        if(e-s>0x400000)continue;
        unsigned char*b=(unsigned char*)s;
        /* scan for high-entropy runs >=256 */
        int i=0;
        while(i<(int)(e-s)){
            if(ent(b+i,64)>48){
                int j=i; while(j<(int)(e-s)-64 && ent(b+j,64)>40)j+=64;
                int len=j-i;
                if(len>=256){
                    char fn[64];sprintf(fn,"/tmp/hdcp_%s_%d_%lx.bin",tag,idx++,(unsigned long)b+i);
                    FILE*o=fopen(fn,"wb");fwrite(b+i,1,len<4096?len:4096,o);fclose(o);
                    printf("%s region %s+%x len~%d -> %s\n",tag,path,i,len,fn);
                }
                i=j;
            } else i+=64;
        }
    }
    fclose(f);
}
int main(){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libhdcpCA.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen fail %s\n",dlerror());return 1;}
    int(*Open)(void)=dlsym(h,"HCS_OpenSession");
    int(*SRD)(int,const char*)=dlsym(h,"HCS_SecureReadDeviceKey");
    printf("OpenSession=%d\n",Open());
    scan("before");
    int rr=SRD(1,"/certificate/hdcp2_key.bin");
    printf("SRD(rx)=%d\n",rr);
    scan("after");
    return 0;
}
