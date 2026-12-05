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
extern MS_BOOL MsOS_MPool_Init(void);
extern MS_BOOL MsOS_MPool_Mapping_Dynamic(MS_U8 u8MiuSel, MS_U32 u32Offset,
        MS_U32 u32MapSize, MS_BOOL bNonCache);
extern MS_U32 MsOS_MPool_PA2KSEG1(MS_U32 pAddrPhys);
extern MS_U32 MApi_VDEC_EX_V2_Init(void *a0, void *a1);
extern VDEC_EX_Result MApi_VDEC_EX_Exit(VDEC_StreamId *pStreamId);
extern VDEC_EX_Result MApi_VDEC_EX_FireDecCmd(VDEC_StreamId *pStreamId);
extern VDEC_EX_Result MApi_VDEC_EX_EnableESBuffMalloc(VDEC_StreamId *pStreamId, MS_BOOL bEnable);
extern VDEC_EX_Result MApi_VDEC_EX_GetESBuff(VDEC_StreamId *pStreamId, MS_U32 u32ReqSize, MS_U32 *u32AvailSize, MS_PHYADDR *u32Addr);
extern VDEC_EX_Result MApi_VDEC_EX_GetControl(VDEC_StreamId *pStreamId, VDEC_EX_User_Cmd cmd_id, MS_U32 *param);
extern MS_U32 MApi_VDEC_EX_GetErrCnt(VDEC_StreamId *pStreamId);
extern MS_U32 MApi_VDEC_EX_GetSkipCnt(VDEC_StreamId *pStreamId);
extern MS_U32 MApi_VDEC_EX_GetPTS(VDEC_StreamId *pStreamId);
extern MS_U32 MApi_VDEC_EX_GetNextPTS(VDEC_StreamId *pStreamId);
extern VDEC_EX_Result MApi_VDEC_EX_IsAllBufferEmpty(VDEC_StreamId *pStreamId);

int main(int argc, char **argv)
{
    /*
     * This legacy probe embeds fixed VDEC carve-out addresses and includes a
     * stream-release mode. Neither is valid for an independently-owned VDEC
     * session. Keep the source as an RE reference, but make the executable
     * fail closed until it is replaced by a CMA-owned implementation.
     */
    (void)argc;
    (void)argv;
    fputs("vdecprobe is disabled: fixed VDEC mappings and foreign-stream release are unsafe.\n",
          stderr);
    return 64;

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

    /* "vdecprobe release": try to free a leaked/held stream (e.g. sid 0x4040)
     * without a cold boot. Pause+Flush first since a session may be live. */
    if (argc > 1 && !strcmp(argv[1], "release")) {
        VDEC_StreamId rsid;
        memset(&rsid, 0, sizeof(rsid));
        rsid.u32Id = 0x4040;
        rsid.u32Version = 0;
        printf("release: Pause -> 0x%x\n", MApi_VDEC_EX_Pause(&rsid));
        printf("release: Flush -> 0x%x\n", MApi_VDEC_EX_Flush(&rsid, E_VDEC_EX_FREEZE_AT_CUR_PIC));
        printf("release: Exit  -> 0x%x\n", MApi_VDEC_EX_Exit(&rsid));
        VDEC_StreamId fsid;
        memset(&fsid, 0, sizeof(fsid));
        r = MApi_VDEC_EX_GetFreeStream(&fsid, sizeof(fsid), E_VDEC_EX_MAIN_STREAM, E_VDEC_EX_CODEC_TYPE_H264);
        printf("GetFreeStream after -> 0x%x sid.id=0x%x\n", r, fsid.u32Id);
        return 0;
    }

    /* Register VDEC carve-out regions in this process's PA->VA map
     * (replicates stock MMPlayer ctor via MMAPInfo+mmap.ini).
     * Without it MS_PA2KSEG1() returns NULL inside Init -> FW buffer
     * VA translation fails -> HAL_VPU_EX_LoadCode fail. */
    if (MsOS_MPool_Init()) {
        static const struct { MS_U32 pa, len; const char *name; } vdec_regions[] = {
            { 0x087C0000, 0x00300000, "VDEC_CPU" },
            { 0x08AC0000, 0x00060000, "VDEC_SHARE_MEM" },
            { 0x08C00000, 0x01000000, "VDEC_BITSTREAM" },
            { 0x09C00000, 0x0AC00000, "VDEC_FRAMEBUFFER" },
        };
        for (unsigned i = 0; i < sizeof(vdec_regions)/sizeof(vdec_regions[0]); i++) {
            MS_U32 pa = vdec_regions[i].pa;
            MS_U32 before = MsOS_MPool_PA2KSEG1(pa);
            MS_BOOL ok = MsOS_MPool_Mapping_Dynamic(0, pa, vdec_regions[i].len, 1);
            printf("map %-16s -> %d  PA2KSEG1 %s->0x%x\n",
                   vdec_regions[i].name, ok, before ? "ok" : "NULL",
                   MsOS_MPool_PA2KSEG1(pa));
        }
    } else {
        printf("MPool_Init failed\n");
    }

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
        /* preset display path connect (cmd 0x2310): kernel writes preset
         * table -> V2_Init calls MDrv_HVD_EX_PreConnectDispPath */
        {
            struct disp_path { unsigned char b; unsigned char pad[3]; unsigned int id; } dp;
            struct disp_path *p2 = &dp;
            void *p1 = &p2;
            void *p0 = &p1;
            memset(&dp, 0, sizeof(dp));
            dp.b = 1; dp.id = 0;
            r = MApi_VDEC_EX_PreSetControl(&sid, (VDEC_EX_User_Cmd)0x2310, (MS_U32)&p0);
            printf("PreSetControl DISP_PATH(0x2310) -> 0x%x\n", r);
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
        ip.SysConfig.eDbgMsgLevel  = E_VDEC_EX_DBG_LEVEL_DBG;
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
        ip.VideoInfo.u16Width[0]   = 640;
        ip.VideoInfo.u16Height[0]  = 360;
        ip.VideoInfo.u32FrameRate  = 30;
        ip.VideoInfo.u32FrameRateBase = 1;
        ip.VideoInfo.u16NumSizes    = 1;
        /* "*_avcc" input = length-prefixed NALs (no start codes), like MP4/MKV */
        ip.VideoInfo.bWithoutNalStCode = (argc > 1 && strstr(argv[1], "avcc")) ? 1 : 0;
        r = MApi_VDEC_EX_Init(&sid, &ip);
        printf("VDEC_EX_Init(mmap) -> 0x%x\n", r);
        if (r != E_VDEC_EX_OK) {
            printf("Init FAILED\n");
            MApi_VDEC_EX_Exit(&sid);
            return 1;
        }

        /* feed H.264 Annex-B: write ES into the bitstream buffer, then push
         * DecCmd chunks pointing at it (stock model: app-owned ES buffer) */
        r = MApi_VDEC_EX_Play(&sid);
        printf("Play -> 0x%x\n", r);

        /* display-outside mode (OpenMAX path): decoder outputs frames to a
         * queue the app pulls, no GOP/MVOP scanout needed */
        {
            MS_U32 dr = MApi_VDEC_EX_SetControl(&sid, (VDEC_EX_User_Cmd)12, 1);
            printf("SetControl DISP_OUTSIDE(12)=1 -> 0x%x\n", dr);
        }

        const char *h264 = argc > 1 ? argv[1] : "/tmp/test.h264";
        FILE *f = fopen(h264, "rb");
        if (!f) { perror("open h264"); MApi_VDEC_EX_Exit(&sid); return 1; }
        fseek(f, 0, SEEK_END); long eslen = ftell(f); fseek(f, 0, SEEK_SET);
        unsigned char *es = malloc(eslen);
        fread(es, 1, eslen, f); fclose(f);
        printf("ES: %s %ld bytes\n", h264, eslen);

        MS_PHYADDR es_pa = 0x008C00000;   /* VDEC_BITSTREAM buffer base */
        MS_U32 esva = MsOS_MPool_PA2KSEG1(es_pa);
        if (!esva) {
            MS_U32 base = MsOS_MPool_PA2KSEG1(0x008C00000);
            if (base) esva = base;
        }
        if (!esva) { printf("no VA for ES buffer\n"); MApi_VDEC_EX_Exit(&sid); return 1; }
        memcpy((void*)esva, es, eslen);
        __sync_synchronize();
        printf("ES written PA 0x%x head=%02x%02x%02x%02x\n", es_pa,
               ((unsigned char*)esva)[0], ((unsigned char*)esva)[1],
               ((unsigned char*)esva)[2], ((unsigned char*)esva)[3]);

        /* FB baseline before feed */
        {
            MS_U32 fbva0 = MsOS_MPool_PA2KSEG1(0x009C00000);
            if (fbva0) {
                volatile unsigned char *fb0 = (volatile unsigned char*)fbva0;
                printf("FB pre-feed head: %02x %02x %02x %02x @0x10000: %02x %02x\n",
                       fb0[0], fb0[1], fb0[2], fb0[3], fb0[0x10000], fb0[0x10001]);
            }
        }
        printf("pre-feed: DecQVacancy=%u ESRead=0x%x ESWrite=0x%x FrameCnt=%u\n",
               MApi_VDEC_EX_GetDecQVacancy(&sid),
               MApi_VDEC_EX_GetESReadPtr(&sid), MApi_VDEC_EX_GetESWritePtr(&sid),
               MApi_VDEC_EX_GetFrameCnt(&sid));
        long off = 0; int pushed = 0, got = 0;
        while (off < eslen) {
            MS_U32 n = (MS_U32)(eslen - off) < 0x40000 ? (MS_U32)(eslen - off) : 0x40000;
            VDEC_EX_DecCmd cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.u32StAddr    = es_pa + (MS_U32)off;
            cmd.u32Size      = n;
            cmd.u32Timestamp = (MS_U32)off;
            cmd.u32ID_L      = (MS_U32)off;   /* unique id per chunk */
            cmd.u32ID_H      = 0x56444331;    /* 'VDC1' */
            r = MApi_VDEC_EX_PushDecQ(&sid, &cmd);
            if (pushed == 0)
                printf("PushDecQ -> 0x%x addr=0x%x size=0x%x\n", r, cmd.u32StAddr, n);
            MApi_VDEC_EX_FireDecCmd(&sid);
            /* HVD fire: V2_SetControl 0x802 -> MDrv_HVD_EX_PushQueue_Fire
             * (FireDecCmd is a no-op for HVD-type streams) */
            {
                MS_U32 fr = MApi_VDEC_EX_SetControl(&sid, (VDEC_EX_User_Cmd)0x802, 0);
                if (pushed == 0) printf("SetControl 0x802(fire) -> 0x%x\n", fr);
            }
            off += n; pushed++;
            usleep(2000);
            /* opportunistic frame drain */
            VDEC_EX_DispFrame *df = NULL;
            if (MApi_VDEC_EX_GetNextDispFrame(&sid, &df) == E_VDEC_EX_OK && df) {
                printf("frame %d: %ux%u type=%d pts=%u luma=0x%x chroma=0x%x pitch=%u\n",
                       got, df->stFrmInfo.u16Width, df->stFrmInfo.u16Height,
                       df->stFrmInfo.eFrameType, df->stFrmInfo.u32TimeStamp,
                       df->stFrmInfo.u32LumaAddr, df->stFrmInfo.u32ChromaAddr,
                       df->stFrmInfo.u16Pitch);
                MApi_VDEC_EX_ReleaseFrame(&sid, df);
                got++;
            }
        }
        printf("fed %ld/%ld bytes in %d pushes, got %d frames\n", off, eslen, pushed, got);

        /* drain remaining decoded frames */
        for (int i = 0; i < 400 && got <= 40; i++) {
            VDEC_EX_DispFrame *df = NULL;
            if (MApi_VDEC_EX_GetNextDispFrame(&sid, &df) == E_VDEC_EX_OK && df) {
                printf("frame %d: %ux%u type=%d pts=%u luma=0x%x chroma=0x%x pitch=%u\n",
                       got, df->stFrmInfo.u16Width, df->stFrmInfo.u16Height,
                       df->stFrmInfo.eFrameType, df->stFrmInfo.u32TimeStamp,
                       df->stFrmInfo.u32LumaAddr, df->stFrmInfo.u32ChromaAddr,
                       df->stFrmInfo.u16Pitch);
                MApi_VDEC_EX_ReleaseFrame(&sid, df);
                got++;
            } else usleep(20000);
        }
        /* decode diagnostics */
        printf("diag: ValidStream=0x%x IFrame=0x%x FrameRdy=0x%x SeqChg=0x%x ErrCode=0x%x FrameCnt=%u\n",
               MApi_VDEC_EX_IsWithValidStream(&sid),
               MApi_VDEC_EX_IsIFrameFound(&sid),
               MApi_VDEC_EX_IsFrameRdy(&sid),
               MApi_VDEC_EX_IsSeqChg(&sid),
               MApi_VDEC_EX_GetErrCode(&sid),
               MApi_VDEC_EX_GetFrameCnt(&sid));
        printf("diag: ESReadPtr=0x%x ESWritePtr=0x%x DecQVacancy=%u\n",
               MApi_VDEC_EX_GetESReadPtr(&sid),
               MApi_VDEC_EX_GetESWritePtr(&sid),
               MApi_VDEC_EX_GetDecQVacancy(&sid));
        {
            VDEC_EX_FrameInfo fi;
            memset(&fi, 0, sizeof(fi));
            MS_U32 rr = MApi_VDEC_EX_GetDecFrameInfo(&sid, &fi);
            printf("GetDecFrameInfo -> 0x%x: %ux%u luma=0x%x chroma=0x%x pitch=%u type=%d pts=%u\n",
                   rr, fi.u16Width, fi.u16Height, fi.u32LumaAddr, fi.u32ChromaAddr,
                   fi.u16Pitch, fi.eFrameType, fi.u32TimeStamp);
            memset(&fi, 0, sizeof(fi));
            rr = MApi_VDEC_EX_GetDispFrameInfo(&sid, &fi);
            printf("GetDispFrameInfo -> 0x%x: %ux%u luma=0x%x chroma=0x%x pitch=%u type=%d pts=%u\n",
                   rr, fi.u16Width, fi.u16Height, fi.u32LumaAddr, fi.u32ChromaAddr,
                   fi.u16Pitch, fi.eFrameType, fi.u32TimeStamp);
        }
        /* FW state probes via GetControl (0x1000 group) */
        {
            static const struct { MS_U32 cmd; const char *name; } qc[] = {
                {0x1002, "REAL_FRAMERATE"}, {0x100f, "ES_BUFFER_STATUS"},
                {0x1010, "CODEC_TYPE"}, {0x101b, "FW_STATUS_FLAG"},
                {0x100d, "DISP_FRAME_NUM"}, {0x100c, "BBU_Q_NUM"},
                {0x1016, "XC_LOW_DELAY"},
            };
            for (unsigned i = 0; i < sizeof(qc)/sizeof(qc[0]); i++) {
                MS_U32 p = 0xdeadbeef;
                MS_U32 gr = MApi_VDEC_EX_GetControl(&sid, (VDEC_EX_User_Cmd)qc[i].cmd, &p);
                printf("GetControl %s -> 0x%x val=0x%x\n", qc[i].name, gr, p);
            }
            printf("ErrCnt=%u SkipCnt=%u PTS=%u NextPTS=%u AllBufEmpty=0x%x\n",
                   MApi_VDEC_EX_GetErrCnt(&sid), MApi_VDEC_EX_GetSkipCnt(&sid),
                   MApi_VDEC_EX_GetPTS(&sid), MApi_VDEC_EX_GetNextPTS(&sid),
                   MApi_VDEC_EX_IsAllBufferEmpty(&sid));
        }
        /* framebuffer scan: did the FW actually write decoded YUV? */
        {
            MS_U32 fbva = MsOS_MPool_PA2KSEG1(0x009C00000);
            if (fbva) {
                volatile unsigned char *fb = (volatile unsigned char*)fbva;
                unsigned long nz = 0, total = 0;
                /* sample 4KB every 64KB across first 16MB of FB */
                for (unsigned long off = 0; off < 0x1000000; off += 0x10000) {
                    for (int i = 0; i < 256; i++) {
                        total++;
                        if (fb[off + i] != 0 && fb[off + i] != 0x80) nz++;
                    }
                }
                printf("FB scan: %lu/%lu non-zero samples (va=0x%x)\n", nz, total, fbva);
                printf("FB head: %02x %02x %02x %02x %02x %02x %02x %02x\n",
                       fb[0], fb[1], fb[2], fb[3], fb[0x10000], fb[0x10001],
                       fb[0x20000], fb[0x20001]);
            } else printf("FB scan: no VA\n");
        }
        MS_U32 fc = MApi_VDEC_EX_GetFrameCnt(&sid);
        printf("FrameCnt=%u GotFrames=%d ErrCode=0x%x\n", fc, got, MApi_VDEC_EX_GetErrCode(&sid));

        r = MApi_VDEC_EX_Exit(&sid);
        printf("VDEC_EX_Exit -> 0x%x\n", r);
    }

    /* release the PA->VA mappings so repeated runs do not exhaust MsOS ids */
    {
        extern MS_BOOL MsOS_MPool_UnMapping(MS_U32 u32Offset, MS_U32 u32MapSize);
        static const struct { MS_U32 pa, len; } vdec_regions[] = {
            { 0x087C0000, 0x00300000 }, { 0x08AC0000, 0x00060000 },
            { 0x08C00000, 0x01000000 }, { 0x09C00000, 0x0AC00000 },
        };
        for (unsigned i = 0; i < sizeof(vdec_regions)/sizeof(vdec_regions[0]); i++)
            printf("unmap 0x%x/%x -> %d\n", vdec_regions[i].pa, vdec_regions[i].len,
                   MsOS_MPool_UnMapping(vdec_regions[i].pa, vdec_regions[i].len));
    }

    return 0;
}
