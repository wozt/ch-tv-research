#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>
int main(void){
    setvbuf(stdout,0,_IONBF,0);
    void*h=dlopen("libSecureApi.so",RTLD_NOW|RTLD_GLOBAL);
    if(!h)return 1;
    int(*oinit)(void)=dlsym(h,"Oem_Secure_Init");
    int(*dinit)(void)=dlsym(h,"DDI_Secure_Init");
    if(oinit)printf("oinit=%d\n",oinit());
    if(dinit)printf("dinit=%d\n",dinit());
    int(*flen)(void*)=dlsym(h,"DDI_Get_SecureFileLength");
    int(*fread)(void*,void*,int)=dlsym(h,"DDI_Read_SecureFile");
    const char*names[]={
        "/certificate/playready/priv.dat","priv.dat","playready/priv.dat",
        "/certificate/playready/devcerttemplate.dat","devcerttemplate.dat",
        "/certificate/hdcp_key.bin","hdcp_key.bin",
        "/certificate/netflix/padding","padding",
        "/certificate/playready/bgroupcert.dat","bgroupcert.dat",
        "/certificate/playready30/bgroupcert.dat",
        "/certificate/ci_plus_production.bin","ci_plus_production.bin",0};
    uint8_t buf[4096];
    for(int i=0;names[i];i++){
        int r=flen((void*)names[i]);
        printf("len(%s)=%d",names[i],r);
        if(r>0&&r<4000&&fread){memset(buf,0,sizeof buf);
            int r2=fread((void*)names[i],buf,r);printf(" read=%d:",r2);
            for(int j=0;j<48&&j<r;j++)printf(" %02x",buf[j]);}
        printf("\n");
    }
    return 0;
}
