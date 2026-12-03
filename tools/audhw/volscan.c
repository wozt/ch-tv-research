/* volscan.c - scan HAL_SOUND_GetAbsoluteVolume over all audio paths
 * after minimal Utopia init. Paths with non-default values are the
 * ones the system actually uses for volume.
 * usage: volscan [rounds] [delay_ms_between_rounds]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int  MApi_AUDIO_Initialize(void);
extern void MApi_AUDIO_WritePreInitTable(void);
extern unsigned DIPOpen(void **ppInstance, const void *pAttribute);
extern int MsOS_Init(void);
extern int MDrv_MMIO_Init(void);
extern unsigned MApi_AUDIO_GetDspMadBaseAddr(int idx);
extern void MApi_AUDIO_SetDspBaseAddr(int idx, unsigned binBase, unsigned madBase);
extern int  HAL_SOUND_GetAbsoluteVolume(int path);

int main(int argc, char **argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 1;
    int delay = argc > 2 ? atoi(argv[2]) : 0;
    setbuf(stdout, NULL);

    printf("MMIO_Init -> %d\n", MDrv_MMIO_Init());
    printf("MsOS_Init -> %d\n", MsOS_Init());
    void *dip = NULL;
    printf("DIPOpen -> %u inst=%p\n", DIPOpen(&dip, NULL), dip);
    MApi_AUDIO_WritePreInitTable();
    unsigned m0 = MApi_AUDIO_GetDspMadBaseAddr(0);
    unsigned m1 = MApi_AUDIO_GetDspMadBaseAddr(1);
    unsigned m2 = MApi_AUDIO_GetDspMadBaseAddr(2);
    printf("mad bases: 0x%x 0x%x 0x%x\n", m0, m1, m2);
    if (m0) MApi_AUDIO_SetDspBaseAddr(0, 0, m0);
    if (m1) MApi_AUDIO_SetDspBaseAddr(1, 0, m1);
    if (m2) MApi_AUDIO_SetDspBaseAddr(2, 0, m2);
    printf("Initialize -> %d\n", MApi_AUDIO_Initialize());

    for (int r = 0; r < rounds; r++) {
        printf("--- round %d ---\n", r);
        for (int p = 0x00; p <= 0x60; p++) {
            int v = HAL_SOUND_GetAbsoluteVolume(p);
            if (v != 0xc07 && v != 0)
                printf("path 0x%02x = 0x%x\n", p, v);
        }
        if (delay) usleep(delay * 1000);
    }
    return 0;
}
