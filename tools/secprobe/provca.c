#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
int main(int argc,char**argv){
    setvbuf(stdout,NULL,_IONBF,0);
    void*h=dlopen("/mslib/libProvCA_optee.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("dlopen: %s\n",dlerror());return 1;}
    int(*SOpen)(void)=dlsym(h,"SecureOpen");
    int(*SClose)(void)=dlsym(h,"SecureClose");
    int(*SRead)(const char*,unsigned,unsigned char**,unsigned*)=dlsym(h,"SecureRead");
    printf("SOpen=%p SRead=%p\n",SOpen,SRead);
    if(argc<2){printf("usage: %s file\n",argv[0]);return 1;}
    int r=SOpen(); printf("SecureOpen -> %d\n",r);
    if(r!=1)return 1;
    unsigned char *buf=NULL; unsigned int outlen=0;
    int rr=SRead(argv[1],strlen(argv[1]),&buf,&outlen);
    printf("SecureRead(%s) -> %d outlen=%u buf=%p\n",argv[1],rr,outlen,buf);
    if(buf&&outlen){
        for(unsigned i=0;i<outlen&&i<256;i++)printf("%02x ",buf[i]);
        printf("\nlatin: ");
        for(unsigned i=0;i<outlen&&i<200;i++)putchar(buf[i]>=32&&buf[i]<127?buf[i]:'.');
        printf("\n");
        /* utf16 attempt */
        printf("utf16: ");
        for(unsigned i=0;i+1<outlen&&i<400;i+=2){unsigned c=buf[i]|(buf[i+1]<<8);putchar(c>=32&&c<127?c:'.');}
        printf("\n");
    }
    SClose();
    return 0;
}
