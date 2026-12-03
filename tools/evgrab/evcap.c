// evcap: dump input device capabilities (EVIOCGBIT) + identity
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <linux/input.h>
#include <sys/ioctl.h>

int main(int argc,char**argv){
    const char*dev=argc>1?argv[1]:"/dev/input/event0";
    int fd=open(dev,O_RDONLY|O_NONBLOCK);
    if(fd<0){perror("open");return 1;}
    char name[256]={0},phys[256]={0},uniq[256]={0};
    ioctl(fd,EVIOCGNAME(sizeof(name)),name);
    ioctl(fd,EVIOCGPHYS(sizeof(phys)),phys);
    ioctl(fd,EVIOCGUNIQ(sizeof(uniq)),uniq);
    struct input_id id; memset(&id,0,sizeof id);
    ioctl(fd,EVIOCGID,&id);
    printf("dev=%s name=\"%s\" phys=\"%s\" uniq=\"%s\" bus=%04x vendor=%04x product=%04x version=%04x\n",
        dev,name,phys,uniq,id.bustype,id.vendor,id.product,id.version);
    unsigned long evbits[EV_MAX/8/sizeof(long)+2]={0};
    ioctl(fd,EVIOCGBIT(0,sizeof(evbits)),evbits);
    int types[]={EV_SYN,EV_KEY,EV_REL,EV_ABS,EV_MSC,EV_LED,EV_SND,EV_REP,EV_FF,EV_SW,-1};
    const char*tn[]={"SYN","KEY","REL","ABS","MSC","LED","SND","REP","FF","SW"};
    for(int t=0;types[t]>=0;t++){
        if(types[t]<0)break;
        if(!((evbits[types[t]/(8*sizeof(long))]>>(types[t]%(8*sizeof(long))))&1)) continue;
        unsigned long bits[KEY_MAX/8/sizeof(long)+2]; memset(bits,0,sizeof bits);
        ioctl(fd,EVIOCGBIT(types[t],sizeof(bits)),bits);
        printf("%s:",tn[t]);
        for(unsigned i=0;i<sizeof(bits)/sizeof(long)*8*sizeof(long)/8;i++){
            // print nonzero bytes compactly: bit index i -> byte i/8
        }
        // simpler: print set bit indices
        int first=1;
        for(int i=0;i<(int)(sizeof(bits)/sizeof(long)*8*sizeof(long));i++){
            if((bits[i/(8*sizeof(long))]>>(i%(8*sizeof(long))))&1){
                if(!first)printf(",");
                printf("%d",i); first=0;
            }
        }
        printf("\n");
    }
    return 0;
}
