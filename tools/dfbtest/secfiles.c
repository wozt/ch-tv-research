#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("fail %s\n",dlerror());return 1;}
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");
    if(oinit)printf("init=%d\n",oinit());
    int(*flen)(void*)=dlsym(h,"DDI_Get_SecureFileLength");
    int(*fread)(void*,void*,int)=dlsym(h,"DDI_Read_SecureFile");
    int(*fwrite)(void*,void*,int,int)=dlsym(h,"DDI_Write_SecureFile");
    printf("flen=%p fread=%p fwrite=%p\n",flen,fread,fwrite);
    const char*names[]={
        "hdcp2_key.bin","/certificate/hdcp2_key.bin",
        "KpeKph","/key/KpeKph","keyLadder","/certificate/netflix/keyLadder",
        "ProvisionKeyBox.bin","ulpk.dat","potk.dat",
        "zgpriv_inter.dat","oemkey.bin","keybox.bin","deviceid",
        "secure_clock","rtc",0};
    uint8_t buf[1024];
    for(int i=0;names[i];i++){
        if(flen){int r=flen((void*)names[i]);printf("len(%s)=%d",names[i],r);
            if(r>0&&r<2000&&fread){memset(buf,0,sizeof buf);int r2=fread((void*)names[i],buf,r>sizeof buf?sizeof buf:r);
                printf(" read=%d:",r2);for(int j=0;j<32&&j<r;j++)printf(" %02x",buf[j]);}
            printf("\n");}
    }
    return 0;
}
