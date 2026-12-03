/* memdump <start> <size> <out> — dump physical RAM via /dev/mem to file */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc,char**argv){
    if(argc<4){fprintf(stderr,"usage: memdump <start> <size> <out>\n");return 1;}
    unsigned long s=strtoul(argv[1],0,0),sz=strtoul(argv[2],0,0);
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0){perror("mem");return 1;}
    int ofd=open(argv[3],O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(ofd<0){perror("out");return 1;}
    unsigned char b[65536];
    unsigned long done=0;
    while(done<sz){
        size_t want=sizeof b;if(want>sz-done)want=sz-done;
        ssize_t r=pread(fd,b,want,s+done);
        if(r<=0){fprintf(stderr,"read fail @0x%lx\n",s+done);break;}
        ssize_t w=write(ofd,b,r);if(w<=0){perror("write");break;}
        done+=r;
    }
    close(ofd);
    printf("dumped 0x%lx bytes from 0x%lx to %s\n",done,s,argv[3]);
    return 0;
}
