// vdecprobe - minimal MApi_VDEC_EX probe for CHiQ U43H7L (m7322)
// Stage 1: init chain + caps only, no decode yet.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <fcntl.h>
#include <sys/mman.h>

#include "MsTypes.h"
#include "apiVDEC_EX.h"

/* ---- utopia / liblinux ---- */
extern MS_U32 UtopiaInit(void);

/* ---- libMsOS (minimal protos) ---- */
extern MS_BOOL MsOS_Init(void);
extern void  *MsOS_AllocateMemory(MS_U32 u32Size, MS_S32 s32PoolId);
extern MS_BOOL MsOS_FreeMemory(void *pAddress, MS_S32 s32PoolId);
extern MS_U32 MsOS_VA2PA(MS_U32 addr);
extern MS_U32 MApi_VDEC_EX_V2_Init(void *a0, void *a1);
extern VDEC_EX_Result MApi_VDEC_EX_Exit(VDEC_StreamId *pStreamId);
extern VDEC_EX_Result MApi_VDEC_EX_FireDecCmd(VDEC_StreamId *pStreamId);

int main(int argc, char **argv)
{
    MS_U32 r;
    const MSIF_Version *ver = NULL;
    const VDEC_EX_Info *info = NULL;

    setbuf(stdout, NULL);
    printf("== vdecprobe ==\n");

    if (!MsOS_Init())
        printf("MsOS_Init -> FALSE\n");
    else
        printf("MsOS_Init -> TRUE\n");

    r = UtopiaInit();
    printf("UtopiaInit -> 0x%x\n", r);

    r = MApi_VDEC_EX_GetLibVer(&ver);
    printf("GetLibVer -> 0x%x ver=%p\n", r, (void*)ver);
    if (ver) printf("  ver: %.40s\n", (char*)ver);

    r = MApi_VDEC_EX_GetInfo(&info);
    printf("GetInfo -> 0x%x info=%p\n", r, (void*)info);

    {
        VDEC_StreamId sid;
        memset(&sid, 0, sizeof(sid));
        r = MApi_VDEC_EX_GetFreeStream(&sid, sizeof(sid), E_VDEC_EX_MAIN_STREAM, E_VDEC_EX_CODEC_TYPE_H264);
        printf("GetFreeStream -> 0x%x sid.id=0x%x ver=0x%x\n", r, sid.u32Id, sid.u32Version);

        /* scan MsOS pool ids for a working contiguous alloc */
        for (int pid = 0; pid < 72; pid++) {
            void *p = MsOS_AllocateMemory(0x100000, 0x76540000 | pid);
            if (p) {
                MS_U32 pa = MsOS_VA2PA((MS_U32)p);
                printf("pool %d -> %p PA=0x%x\n", pid, p, pa);
                MsOS_FreeMemory(p, 0x76540000 | pid);
            }
        }
        /* preset share memory base before Init (kernel logged ShareInfoAddr=0xffffffff) */
        r = MApi_VDEC_EX_PreSetControl(&sid, (VDEC_EX_User_Cmd)0x2303, 0x008AC0000);
        printf("PreSetControl SHAREMEM_BASE -> 0x%x\n", r);

        /* enable VPU secure mode (cmd 0x2328, param = ptr to u32 mode=1 TRUSTZONE)
         * so Init loads FW via OPTEE TA instead of Normal World flash read */
        {
            unsigned int smode = 1;
            r = MApi_VDEC_EX_PreSetControl(&sid, (VDEC_EX_User_Cmd)0x2328, (MS_U32)(void *)&smode);
            printf("PreSetControl VPU_SECURE(0x2328) -> 0x%x\n", r);
        }

        /* SysConfig with static MMAP buffers from /config/mmap.ini:
         *  VDEC_CPU        0x0087C0000 / 0x300000  -> code buf
         *  VDEC_SHARE_MEM  0x008AC0000 / 0x60000   -> drv proc buf
         *  VDEC_BITSTREAM  0x008C00000 / 0x1000000 -> bitstream buf
         *  VDEC_FRAMEBUFFER 0x009C00000 / 0xAC00000 -> frame buf */
        VDEC_EX_InitParam ip;
        memset(&ip, 0, sizeof(ip));
        ip.u32Version = 0;
        ip.eCodecType = E_VDEC_EX_CODEC_TYPE_H264;
        ip.SysConfig.u32CodeBufAddr      = 0x0087C0000;
        ip.SysConfig.u32CodeBufSize      = 0x000300000;
        ip.SysConfig.u32FrameBufAddr     = 0x009C00000;
        ip.SysConfig.u32FrameBufSize     = 0x0AC00000;
        ip.SysConfig.u32BitstreamBufAddr = 0x008C00000;
        ip.SysConfig.u32BitstreamBufSize = 0x01000000;
        ip.SysConfig.u32DrvProcBufAddr   = 0x008AC0000;
        ip.SysConfig.u32DrvProcBufSize   = 0x00060000;
        ip.SysConfig.eDbgMsgLevel  = E_VDEC_EX_DBG_LEVEL_TRACE;
        /* FW source: argv[2]=type(0 none,1 dram,2 flash) argv[3]=fwaddr argv[4]=fwsize */
        int fwsrc = argc > 2 ? atoi(argv[2]) : E_VDEC_EX_FW_SOURCE_FLASH;
        printf("FWSource=%d FWAddr=0x%x FWSize=0x%x\n", fwsrc,
               (unsigned)ip.SysConfig.u32FWBinaryAddr, (unsigned)ip.SysConfig.u32FWBinarySize);
        ip.SysConfig.eFWSourceType = (VDEC_EX_FWSourceType)fwsrc;
        if (argc > 4) {
            ip.SysConfig.u32FWBinaryAddr = (MS_PHYADDR)strtoul(argv[3], 0, 0);
            ip.SysConfig.u32FWBinarySize = (MS_U32)strtoul(argv[4], 0, 0);
        }
        ip.VideoInfo.eSrcMode      = E_VDEC_EX_SRC_MODE_FILE;
        ip.VideoInfo.u16Width[0]   = 1920;
        ip.VideoInfo.u16Height[0]  = 1080;
        ip.VideoInfo.u32FrameRate  = 30;
        ip.VideoInfo.u32FrameRateBase = 1;
        ip.VideoInfo.u16NumSizes    = 1;
        r = MApi_VDEC_EX_Init(&sid, &ip);
        printf("VDEC_EX_Init(mmap) -> 0x%x\n", r);
        if (r != E_VDEC_EX_OK) {
            printf("Init FAILED\n");
            MApi_VDEC_EX_Exit(&sid);
            return 1;
        }

        /* feed H.264 Annex-B via PushDecQ: ES data at PA in bitstream region */
        r = MApi_VDEC_EX_Play(&sid);
        printf("Play -> 0x%x\n", r);

        const char *h264 = argc > 1 ? argv[1] : "/tmp/test.h264";
        FILE *f = fopen(h264, "rb");
        if (!f) { perror("open h264"); return 1; }
        fseek(f, 0, SEEK_END); long eslen = ftell(f); fseek(f, 0, SEEK_SET);
        unsigned char *es = malloc(eslen);
        fread(es, 1, eslen, f); fclose(f);
        printf("ES: %s %ld bytes\n", h264, eslen);

        /* map PA 0x8C00000 (VDEC_BITSTREAM) via /dev/mem */
        int memfd = open("/dev/mem", O_RDWR | O_SYNC);
        if (memfd < 0) { perror("/dev/mem"); return 1; }
        MS_PHYADDR es_pa = 0x008C00000;
        void *esva = mmap(NULL, (eslen + 0xfff) & ~0xfff, PROT_READ|PROT_WRITE,
                          MAP_SHARED, memfd, es_pa);
        if (esva == MAP_FAILED) { perror("mmap /dev/mem"); return 1; }
        memcpy(esva, es, eslen);
        msync(esva, eslen, MS_SYNC);
        printf("ES written at PA 0x%x\n", es_pa);

        VDEC_EX_DecCmd cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.u32StAddr   = es_pa;
        cmd.u32Size     = eslen;
        cmd.u32Timestamp = 0;
        cmd.u32ID_H     = 0; cmd.u32ID_L = 0;
        r = MApi_VDEC_EX_PushDecQ(&sid, &cmd);
        printf("PushDecQ -> 0x%x\n", r);
        r = MApi_VDEC_EX_FireDecCmd(&sid);
        printf("FireDecCmd -> 0x%x\n", r);

        /* poll for decoded frames */
        for (int i = 0; i < 200; i++) {
            VDEC_EX_DispFrame *df = NULL;
            r = MApi_VDEC_EX_GetNextDispFrame(&sid, &df);
            if (r == 0 && df) {
                printf("frame %d: %ux%u type=%d pts=%u luma=0x%x chroma=0x%x pitch=%u\n",
                       i, df->stFrmInfo.u16Width, df->stFrmInfo.u16Height,
                       df->stFrmInfo.eFrameType, df->stFrmInfo.u32TimeStamp,
                       df->stFrmInfo.u32LumaAddr, df->stFrmInfo.u32ChromaAddr,
                       df->stFrmInfo.u16Pitch);
                MApi_VDEC_EX_ReleaseFrame(&sid, df);
                if (i > 30) break;
            } else {
                usleep(20000);
            }
        }
        MS_U32 fc = MApi_VDEC_EX_GetFrameCnt(&sid);
        printf("FrameCnt=%u ErrCode=0x%x\n", fc, MApi_VDEC_EX_GetErrCode(&sid));

        r = MApi_VDEC_EX_Exit(&sid);
        printf("VDEC_EX_Exit -> 0x%x\n", r);
    }

    return 0;
}
