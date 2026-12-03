#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
int main(int argc,char**argv){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h){printf("fail %s\n",dlerror());return 1;}
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");
    int(*dinit)(void)=dlsym(h,"DDI_Secure_Init");
    int(*vinit)(void)=dlsym(h,"vuduDRM_Secure_Init");
    if(oinit)printf("OemInit=%d\n",oinit());
    if(dinit)printf("DDIInit=%d\n",dinit());
    if(vinit)printf("VuduInit=%d\n",vinit());
    int(*flen)(void*)=dlsym(h,"DDI_Get_SecureFileLength");
    int(*fread)(void*,void*,int)=dlsym(h,"DDI_Read_SecureFile");
    const char*names[]={
        "hdcp2_key.bin","/certificate/hdcp2_key.bin","KpeKph","/key/KpeKph",
        "keyLadder","ProvisionKeyBox.bin","ulpk.dat","potk.dat",
        "zgpriv_inter.dat","oemkey.bin","keybox.bin","deviceid","rtc",0};
    uint8_t buf[2048];
    for(int i=0;names[i];i++){
        if(!flen)break;
        int r=flen((void*)names[i]);
        printf("len(%s)=%d",names[i],r);
        if(r>0&&r<1800&&fread){memset(buf,0,sizeof buf);
            int r2=fread((void*)names[i],buf,r);printf(" read=%d:",r2);
            for(int j=0;j<48&&j<r;j++)printf(" %02x",buf[j]);}
        printf("\n");
    }
    return 0;
}
