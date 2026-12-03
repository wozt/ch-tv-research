// tvpagemap - translate virtual->physical via /proc/PID/pagemap
// usage: tvpagemap PID VADDR_HEX [COUNT_PAGES]
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc,char**argv){
    if(argc<3){fprintf(stderr,"usage: tvpagemap PID VADDR [N]\n");return 1;}
    int pid=atoi(argv[1]);
    unsigned long va=strtoul(argv[2],0,0);
    int n=argc>3?atoi(argv[3]):1;
    char path[64];snprintf(path,64,"/proc/%d/pagemap",pid);
    int fd=open(path,O_RDONLY);if(fd<0){perror("pagemap");return 1;}
    for(int i=0;i<n;i++){
        unsigned long v=va+(unsigned long)i*4096;
        uint64_t e=0;
        off_t off=(v>>12)*8;
        if(pread(fd,&e,8,off)!=8){perror("pread");break;}
        int present=e&(1ULL<<63);
        uint64_t pfn=e&((1ULL<<55)-1);
        printf("va=0x%08lx entry=0x%016lx %s phys=0x%08lx\n",
               v,(unsigned long)e,present?"PRESENT":"absent",
               present?(unsigned long)(pfn<<12):0UL);
    }
    return 0;
}
