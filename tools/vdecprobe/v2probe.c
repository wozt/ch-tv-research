// v2probe - MApi_VDEC_EX_V2 probe for CHiQ U43H7L (m7322)
// Uses the V2 API which routes FW load through the OPTEE TA.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>

#include "MsTypes.h"
#include "apiVDEC_EX.h"
#include "apiVDEC_EX_v2.h"

/* ---- utopia / liblinux ---- */
extern MS_U32 UtopiaInit(void);

/* ---- libMsOS (minimal protos) ---- */
extern MS_BOOL MsOS_Init(void);
extern void  *MsOS_AllocateMemory(MS_U32 u32Size, MS_S32 s32PoolId);
extern MS_BOOL MsOS_FreeMemory(void *pAddress, MS_S32 s32PoolId);
extern MS_BOOL MsOS_InfoMemoryPool(MS_S32 s32PoolId, void **pPoolAddr,
        MS_U32 *pu32PoolSize, MS_U32 *pu32FreeSize, MS_U32 *pu32LargestFreeBlockSize);
extern MS_U32 MsOS_VA2PA(MS_U32 addr);
extern MS_BOOL MsOS_MPool_Init(void);
extern MS_BOOL MsOS_MPool_Get(void **pAddrVirt, MS_U32 *pu32AddrPhys,
        MS_U32 *pu32Size, MS_BOOL bNonCache);
extern MS_U32 MApi_VDEC_EX_V2_GetFreeStream(void *pInfo, MS_U32 u32Size,
        VDEC_EX_V2_Stream eStreamType, VDEC_EX_V2_CodecType eCodecType);
extern MS_U32 MApi_VDEC_EX_V2_Init(void *a0, void *a1);
extern MS_U32 _MApi_VDEC_EX_V2_Exit(void *a0);
extern MS_U32 _MApi_VDEC_EX_V2_Play(void *a0);
extern MS_U32 _MApi_VDEC_EX_V2_PushDecQ(void *a0, void *a1);
extern MS_U32 _MApi_VDEC_EX_V2_GetNextDispFrame(void *a0, void *a1);
extern MS_U32 _MApi_VDEC_EX_V2_ReleaseFrame(void *a0, void *a1);
extern MS_U32 _MApi_VDEC_EX_V2_GetFrameCnt(void *a0);
extern MS_U32 _MApi_VDEC_EX_V2_GetErrCode(void *a0);

int main(int argc, char **argv)
{
    MS_U32 r;
    setbuf(stdout, NULL);
    printf("== v2probe ==\n");

    if (!MsOS_Init())
        printf("MsOS_Init -> FALSE\n");
    else
        printf("MsOS_Init -> TRUE\n");

    r = UtopiaInit();
    printf("UtopiaInit -> 0x%x\n", r);

    {
        VDEC_EX_V2_StreamId sid;
        memset(&sid, 0, sizeof(sid));
        r = MApi_VDEC_EX_V2_GetFreeStream(&sid, sizeof(sid),
                E_VDEC_EX_V2_MAIN_STREAM, E_VDEC_EX_V2_CODEC_TYPE_H264);
        printf("V2 GetFreeStream -> 0x%x sid.id=0x%x ver=0x%x\n",
               r, sid.u32Id, sid.u32Version);

        /* enumerate mapped physical regions via MPool */
        if (MsOS_MPool_Init()) {
            void *va; MS_U32 pa, sz;
            for (int i = 0; i < 64; i++) {
                if (!MsOS_MPool_Get(&va, &pa, &sz, 0)) break;
                printf("mpool[%d] va=%p pa=0x%x size=0x%x\n", i, va, pa, sz);
            }
        } else {
            printf("MPool_Init failed\n");
        }

        /* scan MsOS pools via AllocateMemory for VDEC-sized blocks */
        for (int pid = 0; pid < 96; pid++) {
            MS_S32 poolId = 0x76540000 | pid;
            void *p = MsOS_AllocateMemory(0x1000000, poolId); /* 16MB = BS size */
            if (p) {
                printf("pool 0x%x -> %p PA=0x%x (16MB ok)\n", poolId, p, MsOS_VA2PA((MS_U32)p));
                MsOS_FreeMemory(p, poolId);
            }
        }

        /* SysConfig: allocate real buffers from MsOS pools */
        VDEC_EX_V2_InitParam ip;
        memset(&ip, 0, sizeof(ip));
        ip.u32Version = 0;
        ip.eCodecType = E_VDEC_EX_V2_CODEC_TYPE_H264;
        ip.SysConfig.u32CodeBufAddr      = 0;
        ip.SysConfig.u32CodeBufSize      = 0x000300000;
        ip.SysConfig.u32FrameBufAddr     = 0;
        ip.SysConfig.u32FrameBufSize     = 0x0AC00000;
        ip.SysConfig.u32BitstreamBufAddr = 0;
        ip.SysConfig.u32BitstreamBufSize = 0x01000000;
        ip.SysConfig.u32DrvProcBufAddr   = 0;
        ip.SysConfig.u32DrvProcBufSize   = 0x00060000;
        ip.SysConfig.eDbgMsgLevel  = E_VDEC_EX_V2_DBG_LEVEL_TRACE;
        ip.SysConfig.eFWSourceType = E_VDEC_EX_V2_FW_SOURCE_FLASH;
        ip.VideoInfo.eSrcMode      = E_VDEC_EX_V2_SRC_MODE_FILE;
        ip.VideoInfo.u16Width[0]   = 1920;
        ip.VideoInfo.u16Height[0]  = 1080;
        ip.VideoInfo.u32FrameRate  = 30;
        ip.VideoInfo.u32FrameRateBase = 1;
        ip.VideoInfo.u16NumSizes   = 1;

        r = MApi_VDEC_EX_V2_Init(&sid, &ip);
        printf("V2 Init -> 0x%x\n", r);
        if (r != 0) {
            printf("V2 Init FAILED\n");
            _MApi_VDEC_EX_V2_Exit(&sid);
            return 1;
        }

        r = _MApi_VDEC_EX_V2_Play(&sid);
        printf("V2 Play -> 0x%x\n", r);

        _MApi_VDEC_EX_V2_Exit(&sid);
        printf("V2 Exit done\n");
    }
    return 0;
}
