// tvfac - call the CHiQ TV FactoryManager Binder service (mstar.FactoryManager)
// from a root shell. Links libfactorymanager.so + libmdroid.so (both in /mslib).
//
// Usage:
//   tvfac list                      # show known commands
//   tvfac enableUart|disableUart|uartSwitch|getUartEnv|isUartOn|startUartDebug|setUartEnv <0|1>
//   tvfac disableWdt|enableWdt?
//   tvfac setDebugMode|doReencrypt|storeDbToUsb|genInfoList|genCppFile
//   tvfac checkHDCP1|checkHDCP2|checkWideVine|checkPlayready
//   tvfac getDemoStatus|setDemoStatus <0|1>|isAgingModeOn
//   tvfac keyUpgrade <arg1> <arg2>  (String8 params - use with care)
//   tvfac getAppStatus|setAppStatus <0|1>|stopTvService
//   tvfac getFwVersion|getPQVersion|getPreTVType|getPreAntType|getQmapIpNum
//   tvfac <anyMethodName> [args]    # generic: unknown names tried anyway
//
// All methods return the service status code (0 = OK usually).
// WARNING: some methods change TV state (uart, wdt, reencrypt, keyUpgrade).
// Test read-only getters first.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <dlfcn.h>

namespace android { class String8; }

// Minimal declaration matching libfactorymanager.so mangled symbols.
// Return types don't affect mangling; int is a safe guess (r0 anyway).
class FactoryManager {
public:
    FactoryManager();
    int enableUart();
    int disableUart();
    int uartSwitch();
    int getUartEnv();
    int isUartOn();
    int startUartDebug();
    int setUartEnv(bool);
    int disableWdt();
    int setDebugMode(bool);
    int doReencrypt();
    int storeDbToUsb();
    int genInfoList();
    int genCppFile();
    int checkHDCP1();
    int checkHDCP2();
    int checkWideVine();
    int checkPlayready();
    int getDemoStatus();
    int setDemoStatus(bool);
    int isAgingModeOn();
    int keyUpgrade(android::String8&, android::String8&);
    int getAppStatus();
    int setAppStatus(bool);
    int stopTvService();
    int getFwVersion(int);
    int getPQVersion(int);
    int getPreTVType();
    int getPreAntType();
    int getQmapIpNum();
    int getKernelLogEnable();
    int setKernelLogEnable(bool);
    int getSystemLogEnable();
    int setSystemLogEnable(bool);
    int getUARTToHDMI();
    int setUARTToHDMI(bool);
    int getAutoRFGain();
    int setRFGain(unsigned char);
    int recallChannel();
    int exportAtvChannel();
    int importAtvChannel();
    int disconnect();
};

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("tvfac - FactoryManager binder client\n"
               "  tvfac <method> [args]\n"
               "  getters: getUartEnv isUartOn getDemoStatus isAgingModeOn getAppStatus\n"
               "           getFwVersion <ch> getPQVersion getPreTVType getPreAntType\n"
               "           getQmapIpNum getKernelLogEnable getSystemLogEnable\n"
               "           getUARTToHDMI getAutoRFGain\n"
               "  actions: enableUart disableUart uartSwitch startUartDebug setUartEnv <0|1>\n"
               "           disableWdt setDebugMode <0|1> doReencrypt storeDbToUsb\n"
               "           genInfoList genCppFile checkHDCP1 checkHDCP2\n"
               "           checkWideVine checkPlayready setDemoStatus <0|1>\n"
               "           setAppStatus <0|1> stopTvService setKernelLogEnable <0|1>\n"
               "           setSystemLogEnable <0|1> setUARTToHDMI <0|1>\n"
               "           setRFGain <v> recallChannel exportAtvChannel importAtvChannel\n");
        return 2;
    }
    const char *m = argv[1];
    int a1 = argc > 2 ? atoi(argv[2]) : 0;
    FactoryManager fm;
    int r = -9999;
#define TRY0(name) if(!strcmp(m,#name)){r=fm.name();}
#define TRY1(name) if(!strcmp(m,#name)){r=fm.name(a1);}
#define CHAIN \
    TRY0(enableUart) TRY0(disableUart) TRY0(uartSwitch) \
    TRY0(getUartEnv) TRY0(isUartOn) TRY1(setUartEnv) TRY0(startUartDebug) \
    TRY0(disableWdt) TRY1(setDebugMode) TRY0(doReencrypt) \
    TRY0(storeDbToUsb) TRY0(genInfoList) TRY0(genCppFile) \
    TRY0(checkHDCP1) TRY0(checkHDCP2) TRY0(checkWideVine) \
    TRY0(checkPlayready) TRY0(getDemoStatus) TRY1(setDemoStatus) \
    TRY0(isAgingModeOn) TRY0(getAppStatus) TRY1(setAppStatus) \
    TRY0(stopTvService) TRY1(getFwVersion) TRY1(getPQVersion) \
    TRY0(getPreTVType) TRY0(getPreAntType) TRY0(getQmapIpNum) \
    TRY0(getKernelLogEnable) TRY1(setKernelLogEnable) \
    TRY0(getSystemLogEnable) TRY1(setSystemLogEnable) \
    TRY0(getUARTToHDMI) TRY1(setUARTToHDMI) \
    TRY0(getAutoRFGain) TRY1(setRFGain) \
    TRY0(recallChannel) TRY0(exportAtvChannel) TRY0(importAtvChannel) \
    TRY0(disconnect)
    if (r == -9999) {
        CHAIN
    }
    if (r == -9999) { fprintf(stderr, "unknown method '%s'\n", m); return 2; }
    printf("%s -> %d\n", m, r);
    return r == 0 ? 0 : 1;
}
