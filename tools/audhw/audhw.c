// audhw - probe for MStar MAD hardware MP3 decode via libapiAUDIO.so
// Follows the U-Boot MONACO power-on-music flow:
//   MsOS_Init -> DIPOpen -> WritePreInitTable -> Initialize
//   -> SetSystem(MP3) -> MM2_initAesInfo -> checkAesInfo (ES buffer)
//   -> PLAYMM_FILE2 -> write ES data -> MM2_inputAesFinished
// Build: tools/audhw/build.sh (soft-float, links /mslib/utopia/libapiAUDIO.so)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <errno.h>
#include <signal.h>
#include <time.h>

typedef unsigned char  MS_U8;
typedef unsigned short MS_U16;
typedef unsigned int   MS_U32;
typedef unsigned long long MS_U64;
typedef int            MS_BOOL;

// En_DVB_decSystemType
#define MSAPI_AUD_DVB_MP3        0x05
// En_DVB_decCmdType
#define DECCMD_STOP              0x00
#define DECCMD_PLAY              0x01
#define DECCMD_PLAYFILE          0x05
#define DECCMD_PLAYMM_FILE2      0x0C
// Audio_COMM_infoType (values from drvAUDIO_if.h)
#define INFO_DecStatus           0x00
#define INFO_SampleRate          0x01
#define INFO_MMFileSize          0x05
#define INFO_DEC1_BufferSize     0x09
#define INFO_DEC1_BufferAddr     0x0A
#define INFO_DEC1_MMTag          0x0B
#define INFO_DEC1_ESBufferSize   0x0D
#define INFO_DEC1_PCMBufferSize  0x0E
#define INFO_Get_UNI_ES_Base     0x3E
#define INFO_Get_UNI_ES_Size     0x3F
#define INFO_Get_UNI_PCM_Base    0x40
#define INFO_Get_UNI_PCM_Size    0x41
#define INFO_Set_UNI_ES_Wptr      0x31
#define INFO_Get_UNI_ES_MEMCNT    0x32
#define INFO_ADEC1_UNI_PCMOutCnt  0x89
#define INFO_ADEC1_UNI_pcm_wptr   0x8A
#define INFO_ADEC1_pcmBuf_level  0x83
#define INFO_ADEC1_okFrmCnt      0x79
#define INFO_ADEC1_errFrmCnt     0x7A
#define INFO_ADEC1_sampleRate    0x74
#define INFO_ADEC1_esReqFlag     0x7E
#define INFO_ADEC1_esReqAddr     0x7F
#define INFO_ADEC1_esReqSize     0x80
#define INFO_ADEC1_esDataRdy     0x81
#define INFO_ADEC1_esCurrLevel   0x82
// ADEC2 block = ADEC1 + 0x30
#define INFO_ADEC2_UNI_PCMOutCnt  0xBA
#define INFO_ADEC2_UNI_pcm_wptr   0xBB
#define INFO_ADEC2_pcmBuf_level   0xB3
#define INFO_ADEC2_okFrmCnt       0xA9
#define INFO_ADEC2_errFrmCnt      0xAA
#define INFO_ADEC2_sampleRate     0xA4
// AUDIO_DEC_ID
#define AU_DEC_ID1               0
// FILE_SIZE: 1KB=0..64KB=6
#define FILE_SIZE_64KB           6

// AES_INFO (drvAUDIO_if.h)
typedef struct {
    MS_U32 aes_base_addr;
    MS_U32 aes_end_addr;
    MS_U32 aes_BufSize;
    MS_U32 aes_write_addr;
    MS_U32 aes_read_addr;
    MS_U32 aes_freeSpace;
    MS_U32 aes_level;
    MS_U32 aes_ptsCnt;
    MS_U64 aes_lastPTS;
} AES_INFO;

extern int  MApi_AUDIO_Initialize(void);
extern int  MApi_AUDIO_ExitAudioSystem(void);
extern void MApi_AUDIO_WritePreInitTable(void);
extern int  MApi_AUDIO_SetSystem(int enDecSystem);
extern int  MApi_AUDIO_GetDecSysSupportStatus(int enDecSystem);
extern void MApi_AUDIO_SetCommand(int enDecComamnd);
extern int  MApi_AUDIO_GetCommand(int decoderNo);
extern int  MApi_AUDIO_GetDecStatus(void);
extern int  MApi_AUDIO_MM2_initAesInfo(int dec_id);
extern int  MApi_AUDIO_CheckInputRequest(unsigned *wrtAddr, unsigned *wrtBytes);
extern int  MApi_AUDIO_MM_CheckInputRequest(int decNo, unsigned *wrtAddr, unsigned *wrtBytes);
extern int  MApi_AUDIO_MM_CheckPlayDone(int decNo);
extern void MApi_AUDIO_MM_SetInput(int decNo, int tag);
extern int  MApi_AUDIO_OpenDecodeSystem(void *pStatus);
extern int  MApi_AUDIO_UNI_CheckDecodeDone(unsigned *wrtAddr, unsigned *wrtBytes);
extern void MApi_AUDIO_UNI_SetOutput(unsigned pcmOutCnt);
extern unsigned MApi_AUDIO_UNI_Get_OutPCMLevel(void);
extern void MApi_AUDIO_FileEndNotification(void);
extern void MApi_AUDIO_FileEndDataHandle(unsigned u32DataLeft);
extern int  MApi_AUDIO_SetDecodeSystem(int decId, void *pStatus);
extern int  MApi_AUDIO_SendIntrupt(int dsp, int cmd);
extern int  MApi_AUDIO_MM2_checkAesInfo(int dec_id, AES_INFO *aes_info);
extern int  MApi_AUDIO_MM2_inputAesFinished(int dec_id, unsigned es_size, int ptsExist, unsigned long long pts);
extern int  MApi_AUDIO_SetCommAudioInfo(int infoType, unsigned p1, unsigned p2);
extern long long MApi_AUDIO_GetCommAudioInfo(int infoType);
// utopia core (libapiXC.so)
extern unsigned DIPOpen(void **ppInstance, const void *pAttribute);
extern unsigned DIPClose(void *pInstance);
// libMsOS.so
extern int MsOS_Init(void);
// libdrvMMIO.so
extern int  MDrv_MMIO_Init(void);
extern int  MDrv_MMIO_GetBASE(unsigned *base, unsigned *size, unsigned module);
// libdrvAUDIO.so / libapiAUDIO.so dsp base
extern unsigned MDrv_AUDIO_GetDspMadBaseAddr(int idx);
extern unsigned MApi_AUDIO_GetDspMadBaseAddr(int idx);
extern unsigned MApi_AUDIO_GetDDRInfo(int decId, int info);
extern void MDrv_AUDIO_SetDspBaseAddr(int idx, unsigned binBase, unsigned madBase);
extern void MApi_AUDIO_SetDspBaseAddr(int idx, unsigned binBase, unsigned madBase);
// routing / volume (U-Boot MsDrvAudio.c sequence)
extern void MDrv_AUDIO_SetInputPath(int input, int path);
extern void MDrv_AUDIO_SetInternalPath(int ipath, int output);
extern void MApi_AUDIO_SetAbsoluteVolume(int path, int volHi, int volLo);
extern void MApi_AUDIO_SetMute(int path, int enMute);
extern int  HAL_SOUND_GetAbsoluteVolume(int path);
extern void MApi_AUDIO_StartDecode(void);
extern void MApi_AUDIO_StopDecode(void);
extern int  MApi_AUDIO_SetDecodeCmd(int decId, int cmd);
extern void MApi_AUDIO_SetInput(void);
extern int  MApi_AUDIO_EnableAutoVolume(int enAutoVol);
extern unsigned MApi_AUDIO_CheckPlayDone(void);
extern int  MDrv_AUDIO_DecoderLoadCode(void);
extern int  MsOS_Dcache_Flush(unsigned start, unsigned size);
extern void MsOS_FlushMemory(void);

// read a byte from the AUDIO MMIO space via /dev/mem.
// HAL_AUDIO_ReadByte(reg) maps reg -> byte offset 2*(reg+0x10000)-(reg&1).
static int g_memfd = -1;
static unsigned char *g_abase_map = NULL;
static unsigned g_abase = 0, g_asize = 0;
static int mmio_u8(unsigned reg) {
    if (g_memfd < 0 || !g_abase_map) return -1;
    unsigned off = 2 * (reg + 0x10000) - (reg & 1);
    if (off >= g_asize) return -1;
    return g_abase_map[off];
}
static void mmio_wr8(unsigned reg, unsigned char val) {
    if (g_memfd < 0 || !g_abase_map) return;
    unsigned off = 2 * (reg + 0x10000) - (reg & 1);
    if (off >= g_asize) return;
    g_abase_map[off] = val;
}
// raw snapshot/restore of the T3 volume reg block 0x2d00-0x2d0b
// (byte regs -> consecutive MMIO bytes). Bit-exact: no hi/lo repack.
static unsigned char snapregs[12];
static void vol_regs_save(void) {
    for (int i = 0; i < 12; i++) {
        int v = mmio_u8(0x2d00 + i);
        snapregs[i] = (v < 0) ? 0 : (unsigned char)v;
    }
}
static void vol_regs_restore(void) {
    for (int i = 0; i < 12; i++) mmio_wr8(0x2d00 + i, snapregs[i]);
    MsOS_Dcache_Flush(0, 0);
}
// reconstruct absolute volume for T3 paths 0x30-0x35 from reg pairs
// (same decode as HAL_SOUND_GetAbsoluteVolume):
//   path 0x30+i -> hi reg 0x2d01+2i, lo reg 0x2d00+2i
//   vol = ((hi & 0x7f) << 8) | (lo >> 5)
static int mmio_absvol(int path) {
    int i = path - 0x30;
    if (i < 0 || i > 5) return -1;
    int hi = mmio_u8(0x2d01 + 2 * i);
    int lo = mmio_u8(0x2d00 + 2 * i);
    if (hi < 0 || lo < 0) return -1;
    return ((hi & 0x7f) << 8) | (lo >> 5);
}

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/Customer/skrillex_128b.mp3";
    // argv[5] = max play duration in seconds (0/absent = whole file).
    // SIGTERM/SIGINT/SIGHUP also trigger a clean early stop.
    double maxsec = argc > 5 ? atof(argv[5]) : 0.0;
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig); signal(SIGHUP, on_sig);
    setbuf(stdout, NULL);
    printf("audhw2: file=%s\n", path);

    int fd = open(path, O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    long st_size = lseek(fd, 0, SEEK_END);
    // skip ID3v2 / junk / Xing-Info header frame: find first MPEG audio
    // frame sync (0xFF Ex/Fx, valid hdr) that is NOT a Xing/Info metadata
    // frame (software decoders skip it; the MAD DSP tries to decode it)
    long stream_off = 0;
    {
        static const int kbps_tab[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
        static const int sr_tab[4]  = {44100,48000,32000,0};
        unsigned char hdr[4], tag[4];
        for (long off = 0; off < st_size - 4 && off < 0x100000; off++) {
            if (pread(fd, hdr, 4, off) != 4) break;
            if (hdr[0] == 0xFF && (hdr[1] & 0xE0) == 0xE0) {
                int ver = (hdr[1] >> 3) & 3, layer = (hdr[1] >> 1) & 3;
                if (ver == 1 || layer == 0) continue;
                // MPEG1 LayerIII: Xing/Info sits at frame+0x24;
                // MPEG2/2.5 L3: at frame+0x15 (mono+stereo differ, check both)
                int is_xing = 0;
                for (int t = 0; t < 2 && !is_xing; t++) {
                    long toff = off + (ver == 3 ? 0x24 : 0x15) + t * 4;
                    if (pread(fd, tag, 4, toff) == 4 &&
                        (!memcmp(tag, "Xing", 4) || !memcmp(tag, "Info", 4)))
                        is_xing = 1;
                }
                if (is_xing) {
                    // skip past this frame and keep scanning
                    int bri = (hdr[2] >> 4) & 0xF, sri = (hdr[2] >> 2) & 3;
                    int pad = (hdr[2] >> 1) & 1;
                    int flen = 0;
                    if (layer == 1) {           // Layer III
                        int sr = sr_tab[sri] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
                        if (sr && kbps_tab[bri])
                            flen = (ver == 3 ? 144 : 72) * kbps_tab[bri] * 1000 / sr + pad;
                    }
                    if (flen > 0) { off += flen - 1; continue; }
                }
                stream_off = off; break;
            }
        }
        printf("stream_off=%ld (Xing/Info skipped)\n", stream_off);
    }
    lseek(fd, stream_off, SEEK_SET);
    st_size -= stream_off;
    printf("size=%ld stream_off=%ld\n", st_size, stream_off);

    printf("== MDrv_MMIO_Init ==\n");
    printf("MMIO_Init -> %d\n", MDrv_MMIO_Init());
    unsigned abase = 0, asize = 0;
    int gr = MDrv_MMIO_GetBASE(&abase, &asize, 0x0102 /*MS_MODULE_AUDIO*/);
    printf("GetBASE(AUDIO) -> %d base=0x%x size=0x%x\n", gr, abase, asize);
    g_memfd = open("/dev/mem", O_RDWR | O_SYNC);
    g_abase = abase; g_asize = asize;
    if (g_memfd >= 0 && abase)
        g_abase_map = mmap(NULL, asize, PROT_READ|PROT_WRITE, MAP_SHARED, g_memfd, abase);

    printf("== MsOS_Init ==\n");
    printf("MsOS_Init -> %d\n", MsOS_Init());

    printf("== DIPOpen ==\n");
    void *dip = NULL;
    printf("DIPOpen -> %u inst=%p\n", DIPOpen(&dip, NULL), dip);

    printf("== WritePreInitTable ==\n");
    MApi_AUDIO_WritePreInitTable();

    // U-Boot order: SetDspBaseAddr BEFORE Initialize
    // madBase = GetDspMadBaseAddr(idx); binBase = 0
    unsigned mad0 = MApi_AUDIO_GetDspMadBaseAddr(0);
    unsigned mad1 = MApi_AUDIO_GetDspMadBaseAddr(1);
    unsigned mad2 = MApi_AUDIO_GetDspMadBaseAddr(2);
    printf("mad bases before init: DEC=0x%x SE=0x%x ADV=0x%x\n", mad0, mad1, mad2);
    if (mad0) MApi_AUDIO_SetDspBaseAddr(0, 0, mad0);
    if (mad1) MApi_AUDIO_SetDspBaseAddr(1, 0, mad1);
    if (mad2) MApi_AUDIO_SetDspBaseAddr(2, 0, mad2);
    printf("SetDspBaseAddr done\n");

    // snapshot T3 volume regs BEFORE Initialize resets them — raw MMIO
    // bytes (HAL_SOUND_GetAbsoluteVolume crashes before init)
    vol_regs_save();
    for (int p = 0x30; p <= 0x35; p++)
        printf("pre-init vol path 0x%x = 0x%x (mmio)\n", p, mmio_absvol(p));

    printf("== Initialize ==\n");
    printf("Initialize -> %d\n", MApi_AUDIO_Initialize());
    for (int p = 0x30; p <= 0x37; p++) {
        int v = HAL_SOUND_GetAbsoluteVolume(p);
        printf("vol path 0x%x = 0x%x\n", p, v);
    }
    for (int p = 0x30; p <= 0x35; p++)
        printf("mmio vol path 0x%x = 0x%x\n", p, mmio_absvol(p));
    printf("GetDspMadBaseAddr(DEC=0) -> 0x%x\n", MApi_AUDIO_GetDspMadBaseAddr(0));
    printf("GetDspMadBaseAddr(SE=1)  -> 0x%x\n", MApi_AUDIO_GetDspMadBaseAddr(1));
    printf("GetDspMadBaseAddr(ADV=2) -> 0x%x\n", MApi_AUDIO_GetDspMadBaseAddr(2));

    printf("== output routing ==\n");
    // AUDIO_DSP1_DVB_INPUT=0x00 -> AUDIO_PATH_MAIN=4
    MDrv_AUDIO_SetInputPath(0x00, 4);
    // INTERNAL_PCM=4 -> AUOUT0..3(0-3), SPDIF(4), I2S(5)
    for (int o = 0; o <= 5; o++) MDrv_AUDIO_SetInternalPath(4, o);
    int uivol = argc > 4 ? atoi(argv[4]) : -1;
    printf("routing done\n");

    printf("== DecoderLoadCode ==\n");
    printf("DecoderLoadCode -> %d\n", MDrv_AUDIO_DecoderLoadCode());

    printf("== SetSystem(MP3) ==\n");
    printf("support=%d SetSystem -> %d\n",
           MApi_AUDIO_GetDecSysSupportStatus(MSAPI_AUD_DVB_MP3),
           MApi_AUDIO_SetSystem(MSAPI_AUD_DVB_MP3));

    // volume applied AFTER decoder init (which resets the T3 volume regs):
    // argv[4] = UI volume percent 0-100 = tbl_SoundSetting.Volume / OSD value.
    // Stock chain (MSrv_SSSound::SetVolume, TVOS=1): uiVol -> NLA curve
    // (EN_NLA_VOLUME, LINEAR by default = identity, verified in
    // libmsrv_system_database.so m_stDefaultNLAtbl) -> u8Volume[pct] SDK
    // table -> MApi_AUDIO_SetAbsoluteVolume(path, int, fra) -> ioctl -> DSP.
    // We replicate the final step exactly, on every T3 path 0x30-0x35.
    // -1 = legacy raw MMIO snapshot restore (gives WRONG level — the
    // pre-init regs do not reflect the programmed volume; do not use).
    static const unsigned short u8Volume[101] = {
        0x7F00,0x4700,0x4400,0x4100,0x3E00,0x3C00,0x3A00,0x3800,0x3600,0x3400,0x3200,
        0x3000,0x2E00,0x2D00,0x2C00,0x2B00,0x2A00,0x2900,0x2800,0x2700,0x2600,
        0x2500,0x2400,0x2300,0x2200,0x2100,0x2000,0x1F00,0x1E04,0x1E00,0x1D04,
        0x1D00,0x1C04,0x1C00,0x1B04,0x1B00,0x1A04,0x1A00,0x1904,0x1900,0x1804,
        0x1800,0x1704,0x1700,0x1604,0x1600,0x1504,0x1502,0x1500,0x1406,0x1404,
        0x1402,0x1400,0x1306,0x1304,0x1302,0x1300,0x1206,0x1204,0x1202,0x1200,
        0x1106,0x1104,0x1102,0x1100,0x1006,0x1004,0x1002,0x1000,0x0F07,0x0F06,
        0x0F05,0x0F04,0x0F03,0x0F02,0x0F01,0x0F00,0x0E07,0x0E06,0x0E05,0x0E04,
        0x0E03,0x0E02,0x0E01,0x0E00,0x0D07,0x0D06,0x0D05,0x0D04,0x0D03,0x0D02,
        0x0D01,0x0D00,0x0C07,0x0C06,0x0C05,0x0C04,0x0C03,0x0C02,0x0C01,0x0C00
    };
    if (uivol >= 0) {
        int pct = uivol; if (pct > 100) pct = 100;
        unsigned v = u8Volume[pct];
        printf("raw vol %d -> pct %d -> abs 0x%x\n", uivol, pct, v);
        for (int p = 0x30; p <= 0x35; p++) {
            MApi_AUDIO_SetAbsoluteVolume(p, (v >> 8) & 0xFF, v & 0xFF);
            MApi_AUDIO_SetMute(p, 0);
        }
    } else {
        // restore the pre-init regs bit-exactly = the system's real volume
        vol_regs_restore();
        printf("restored T3 vol regs 0x2d00-0x2d0b from snapshot\n");
        for (int p = 0x30; p <= 0x35; p++) MApi_AUDIO_SetMute(p, 0);
    }

    printf("== disable AutoVolume (AGC pumps gain on quiet content) ==\n");
    printf("EnableAutoVolume(0) -> %d\n", MApi_AUDIO_EnableAutoVolume(0));

    printf("== MM2_initAesInfo ==\n");
    int r = MApi_AUDIO_MM2_initAesInfo(AU_DEC_ID1);
    printf("initAesInfo -> %d\n", r);

    AES_INFO aes; memset(&aes, 0, sizeof(aes));
    r = MApi_AUDIO_MM2_checkAesInfo(AU_DEC_ID1, &aes);
    printf("checkAesInfo -> %d\n", r);
    printf("aes base=0x%x end=0x%x size=0x%x wr=0x%x rd=0x%x free=0x%x lvl=%u ptsCnt=%u lastPTS=%llu\n",
           aes.aes_base_addr, aes.aes_end_addr, aes.aes_BufSize,
           aes.aes_write_addr, aes.aes_read_addr, aes.aes_freeSpace,
           aes.aes_level, aes.aes_ptsCnt, aes.aes_lastPTS);

    long long uniBase = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_ES_Base);
    long long uniSize = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_ES_Size);
    long long dec1Addr = MApi_AUDIO_GetCommAudioInfo(INFO_DEC1_BufferAddr);
    long long dec1EsSz = MApi_AUDIO_GetCommAudioInfo(INFO_DEC1_ESBufferSize);
    printf("UNI_ES_Base=0x%llx UNI_ES_Size=0x%llx DEC1_Addr=0x%llx DEC1_ESBufSz=0x%llx\n",
           uniBase, uniSize, dec1Addr, dec1EsSz);

    // AudioDecStatus_t: bStart,bConnect,bAVSyncOn,bIsAD (4x u8/bool),
    // eGroup(E_CONNECT_MAIN=0), eDSPId(AUDIO_DSP_ID_DEC=0),
    // eSourceType(E_AUDIO_INFO_MM_IN=4), eAudFormat(MP3=5)
    unsigned char st[64]; memset(st, 0, sizeof(st));
    // pack: 4 bools then 4 ints (guess layout, try variants below)
    st[0]=0; st[1]=1; st[2]=0; st[3]=0;
    *(unsigned*)(st+4)  = 0; // eGroup E_CONNECT_MAIN
    *(unsigned*)(st+8)  = 0; // eDSPId DEC
    *(unsigned*)(st+12) = 4; // eSourceType MM_IN
    *(unsigned*)(st+16) = 5; // eAudFormat MP3
    printf("== SetDecodeSystem(DEC1) ==\n");
    printf("SetDecodeSystem -> %d\n", MApi_AUDIO_SetDecodeSystem(AU_DEC_ID1, st));

    printf("== SetCommAudioInfo(MMFileSize) ==\n");
    printf("MMFileSize -> %d\n", MApi_AUDIO_SetCommAudioInfo(INFO_MMFileSize, FILE_SIZE_64KB, 0));
    // DEC2 ES buffer location: BufferSize=0x0F BufferAddr=0x10 MMTag=0x11
    printf("DEC2_ESBufSize=0x%llx DEC2_ESBufAddr=0x%llx DEC1_ESBufSz=0x%llx DEC1_Addr=0x%llx\n",
           MApi_AUDIO_GetCommAudioInfo(0x0F), MApi_AUDIO_GetCommAudioInfo(0x10),
           MApi_AUDIO_GetCommAudioInfo(INFO_DEC1_ESBufferSize),
           MApi_AUDIO_GetCommAudioInfo(INFO_DEC1_BufferAddr));
    for (int d = 0; d < 3; d++)
        printf("GetDDRInfo dec=%d BASE=0x%x SIZE=0x%x\n", d,
               MApi_AUDIO_GetDDRInfo(d, 0), MApi_AUDIO_GetDDRInfo(d, 1));

    // ============ brute-force OpenDecodeSystem field combos ============
    printf("== OpenDecodeSystem sweep ==\n");
    for (int bs = 0; bs < 2; bs++)
    for (int bc = 0; bc < 2; bc++)
    for (int src = 0; src <= 8; src++)
    for (int dsp = 0; dsp <= 2; dsp++) {
        unsigned char t[64]; memset(t, 0, sizeof(t));
        t[0]=bs; t[1]=bc; t[2]=0; t[3]=0;
        *(unsigned*)(t+4)  = 0;      // eGroup E_CONNECT_MAIN
        *(unsigned*)(t+8)  = dsp;    // eDSPId
        *(unsigned*)(t+12) = src;    // eSourceType
        *(unsigned*)(t+16) = 5;      // eAudFormat MP3
        int r = MApi_AUDIO_OpenDecodeSystem(t);
        if (r != -1) printf("  HIT bs=%d bc=%d src=%d dsp=%d -> %d\n", bs, bc, src, dsp, r);
    }
    printf("sweep done\n");

    // ============ MM2 AES streaming (explicit ring pointers) ============
    if (argc > 2 && !strcmp(argv[2], "mm2")) {
        printf("== MM2 AES streaming ==\n");
        MApi_AUDIO_SetCommand(DECCMD_PLAYMM_FILE2);
        usleep(5000);
        int memfd = open("/dev/mem", O_RDWR | O_SYNC);
        int pcmfd = open("/tmp/pcm.raw", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        AES_INFO a; memset(&a, 0, sizeof(a));
        MApi_AUDIO_MM2_checkAesInfo(AU_DEC_ID1, &a);
        printf("aes base=0x%x end=0x%x size=0x%x wr=0x%x rd=0x%x free=0x%x\n",
               a.aes_base_addr, a.aes_end_addr, a.aes_BufSize,
               a.aes_write_addr, a.aes_read_addr, a.aes_freeSpace);
        unsigned fed = 0;
        long idle = 0;
        unsigned wpos = a.aes_base_addr ? a.aes_base_addr : 0x210000;  // ring write pos (offset space)
        for (long i = 0; fed < (unsigned)st_size; i++) {
            memset(&a, 0, sizeof(a));
            MApi_AUDIO_MM2_checkAesInfo(AU_DEC_ID1, &a);
            if (i % 50 == 0)
                printf("t=%ld fed=%u wpos=0x%x rd=0x%x lvl=%u okF=%lld rate=%lld errF=%lld\n",
                       i/50, fed, wpos, a.aes_read_addr, a.aes_level,
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_sampleRate),
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_errFrmCnt));
            // pace: keep the ring from overflowing (lvl = bytes buffered)
            if (a.aes_level > 0x18000) { usleep(1000); if (++idle > 90000) break; continue; }
            idle = 0;
            unsigned bsz = a.aes_BufSize ? a.aes_BufSize : 0x20000;
            unsigned base = a.aes_base_addr, end = a.aes_end_addr;
            if (!end || end <= base) end = base + bsz;
            if (wpos < base) wpos = base;
            if (wpos >= end) wpos = base;
            unsigned tillEnd = end - wpos;
            unsigned chunk = tillEnd < 0x8000 ? tillEnd : 0x8000;
            if (fed + chunk > (unsigned)st_size) chunk = (unsigned)st_size - fed;
            if (!chunk) { wpos = base; continue; }
            unsigned cpu = wpos + 0x7ca0000u + 0x20000000u;
            unsigned moff = cpu & 0xFFFFu;
            size_t mlen = 0x10000 + moff + chunk;
            void *m = mmap(NULL, mlen, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, cpu & ~0xFFFFu);
            if (m == MAP_FAILED) { printf("mmap fail cpu=0x%x wpos=0x%x\n", cpu, wpos); break; }
            ssize_t n = read(fd, (unsigned char*)m + moff, chunk);
            munmap(m, mlen);
            if (n <= 0) break;
            fed += n;
            wpos += n;
            if (wpos >= end) wpos = base;
            MsOS_FlushMemory();
            MApi_AUDIO_MM2_inputAesFinished(AU_DEC_ID1, fed, 0, 0);
        }
        printf("mm2 fed=%u / %ld\n", fed, st_size);
        // drain
        for (int i = 0; i < 600; i++) {
            usleep(100000);
            long long lvl = MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level);
            if (i % 10 == 0)
                printf("drain t=%d pcmLvl=%lld okF=%lld errF=%lld\n", i/10, lvl,
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_errFrmCnt));
            if (lvl <= 0 || MApi_AUDIO_CheckPlayDone()) break;
        }
        printf("final okF=%lld errF=%lld rate=%lld pcmLvl=%lld\n",
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_errFrmCnt),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_sampleRate),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level));
        MApi_AUDIO_SetCommand(DECCMD_STOP);
        MApi_AUDIO_ExitAudioSystem();
        close(fd); return 0;
    }

    // ============ U-Boot DEC1 file-play sequence ============
    // mode "uboot" = PLAYFILE(5) file mode, "frame" = PLAYFRAME(9) ES stream mode
    if (argc > 2 && (!strcmp(argv[2], "uboot") || !strcmp(argv[2], "frame"))) {
        int playcmd = !strcmp(argv[2], "frame") ? 9 /*PLAYFRAME*/ : 5 /*PLAYFILE*/;
        printf("== U-Boot DEC1 %s sequence ==\n", argv[2]);
        int memfd = open("/dev/mem", O_RDWR | O_SYNC);
        int pcmfd = open("/tmp/pcm.raw", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        MApi_AUDIO_SetCommand(DECCMD_STOP);       // 0
        usleep(30000);                            // stock: STOP needs ~30ms settle
        // zero the WHOLE ES ring and the WHOLE PCM ring BEFORE arming the
        // decoder, so no stale audio can play out at start
        {
            void *z = mmap(NULL, 0x20000, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, 0x27eb0000u);
            if (z != MAP_FAILED) { memset(z, 0, 0x20000); munmap(z, 0x20000); }
            long long pb = MApi_AUDIO_GetCommAudioInfo(0x40 /*Get_UNI_PCM_Base*/);
            long long ps = MApi_AUDIO_GetCommAudioInfo(0x41 /*Get_UNI_PCM_Size*/);
            printf("UNI_PCM base=0x%llx size=0x%llx\n", pb, ps);
            if (pb && ps) {
                unsigned cpu0 = (unsigned)pb + 0x20000000u;
                size_t total = ps > 0x400000 ? 0x400000 : (size_t)ps;  // cap 4MB
                for (size_t off = 0; off < total; off += 0x100000) {
                    size_t cl = total - off > 0x100000 ? 0x100000 : total - off;
                    void *zp = mmap(NULL, cl, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, cpu0 + off);
                    if (zp != MAP_FAILED) { memset(zp, 0, cl); munmap(zp, cl); }
                }
            }
            MsOS_FlushMemory();
            printf("ES + PCM rings zeroed\n");
        }
        // reset ES ring pointers to base (0x210000 offset) so a previous run's
        // read position doesn't resume mid-stream
        printf("reset bufAddr -> %d\n", MApi_AUDIO_SetCommAudioInfo(0x0A /*DEC1_BufferAddr*/, 0x210000, 0));
        usleep(5000);
        // MMFileSize class must roughly match real file size (enum: 64KB=6,
        // FILE_SIZE_256=7, FILE_SIZE_512=8)
        int fsize_cls = st_size > 700*1024 ? 8 : (st_size > 200*1024 ? 7 : 6);
        printf("MMFileSize cls=%d -> %d\n", fsize_cls,
               MApi_AUDIO_SetCommAudioInfo(INFO_MMFileSize, fsize_cls, 0));
        usleep(5000);
        MApi_AUDIO_SetCommand(playcmd);
        usleep(10000);
        printf("DEC1_MMTag -> %d\n", MApi_AUDIO_SetCommAudioInfo(INFO_DEC1_MMTag, 1, 0));
        usleep(10000);
        printf("SendIntrupt -> %d\n", MApi_AUDIO_SendIntrupt(0 /*DSP_DEC*/, 0xE0));
        usleep(50000);

        unsigned fed = 0;
        long idle = 0;
        time_t t0 = time(NULL), last_prt = 0, last_vol = 0;
        int timed_out = 0;
        for (long i = 0; fed < (unsigned)st_size; i++) {
            if (g_stop || (maxsec > 0 && difftime(time(NULL), t0) >= maxsec)) {
                timed_out = 1; break;
            }
            unsigned waddr = 0, wbytes = 0;
            int req = MApi_AUDIO_CheckInputRequest(&waddr, &wbytes);  // classic path -> DEC1
            time_t now = time(NULL);
            if (now - last_prt >= 2) {
                last_prt = now;
                printf("t=%ld req=%d addr=0x%x bytes=%u fed=%u dec=%d okF=%lld rate=%lld bufA=0x%llx bufSz=%llu\n",
                       i, req, waddr, wbytes, fed, MApi_AUDIO_GetDecStatus(),
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_sampleRate),
                       MApi_AUDIO_GetCommAudioInfo(0x0A),
                       MApi_AUDIO_GetCommAudioInfo(0x09));
            }
            if (now - last_vol >= 10) {
                last_vol = now;
                printf("vol:");
                for (int p = 0x30; p <= 0x37; p++)
                    printf(" %x=%x", p, HAL_SOUND_GetAbsoluteVolume(p));
                printf("\n");
            }
            if (!req || !wbytes) { usleep(1000); if (++idle > 60000) break; continue; }
            idle = 0;
            unsigned chunk = wbytes;   // MUST fill the whole requested block before SetInput
            int last = 0;
            if (fed + chunk > (unsigned)st_size) { chunk = (unsigned)st_size - fed; last = 1; }
            if (!chunk) break;
            // waddr is DSP bus address: CPU phys = waddr + 0x20000000 (MsOS_PA2BA)
            unsigned cpu = waddr + 0x20000000u;
            unsigned moff = cpu & 0xFFFFu;
            size_t mlen = 0x10000 + moff + wbytes;   // always map the FULL request
            void *m = mmap(NULL, mlen, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, cpu & ~0xFFFFu);
            if (m == MAP_FAILED) { printf("mmap fail cpu=0x%x\n", cpu); break; }
            ssize_t n = read(fd, (unsigned char*)m + moff, chunk);
            munmap(m, mlen);
            if (n <= 0) break;
            fed += n;
            if (last && n < (ssize_t)wbytes) {
                // stock MMA pads the final request with zeros: rewrite the tail
                cpu = waddr + 0x20000000u; moff = cpu & 0xFFFFu;
                mlen = 0x10000 + moff + wbytes;
                m = mmap(NULL, mlen, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, cpu & ~0xFFFFu);
                if (m != MAP_FAILED) {
                    memset((unsigned char*)m + moff + n, 0, wbytes - n);
                    munmap(m, mlen);
                }
            }
            MApi_AUDIO_SetInput();           // notify DSP: data written
            MsOS_FlushMemory();
        }
        printf("uboot fed=%u / %ld done=%u cmd0=%d cmd1=%d%s\n", fed, st_size,
               MApi_AUDIO_CheckPlayDone(), MApi_AUDIO_GetCommand(0), MApi_AUDIO_GetCommand(1),
               timed_out ? " EARLY-STOP" : "");
        if (timed_out || g_stop) {
            // clean early exit: no FileEnd (file not finished), brief drain,
            // STOP the decoder, leave no DSP state hanging for the next run
            for (int i = 0; i < 15 && !g_stop; i++) {
                usleep(100000);
                if (MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level) <= 0) break;
            }
            MApi_AUDIO_SetCommand(DECCMD_STOP);
            usleep(30000);
            MApi_AUDIO_ExitAudioSystem();
            close(fd); return 0;
        }
        MApi_AUDIO_FileEndDataHandle(0);
        MApi_AUDIO_FileEndNotification();
        // drain: wait until the PCM buffer empties (decoder keeps playing out)
        for (int i = 0; i < 600 && !g_stop; i++) {
            usleep(100000);
            long long lvl = MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level);
            if (i % 10 == 0)
                printf("drain t=%d pcmLvl=%lld okF=%lld\n", i/10, lvl,
                       MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt));
            if (lvl <= 0 || MApi_AUDIO_CheckPlayDone()) break;
        }
        // dump UNI_PCM: did DEC1 write real PCM?
        long long pb = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_PCM_Base);
        long long ps = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_PCM_Size);
        printf("UNI_PCM base=0x%llx size=0x%llx\n", pb, ps);
        if (pb && ps) {
            size_t ml = ps > 0x800000 ? 0x800000 : (size_t)ps;
            void *pm = mmap(NULL, ml, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, (unsigned)pb + 0x20000000u);
            if (pm != MAP_FAILED) {
                unsigned char *p = pm; int nz=0, dead=0, fn=-1, ln=-1;
                for (long i = 0; i < (long)ml-1; i += 2) {
                    unsigned short v = *(unsigned short*)(p+i);
                    if (v != 0xBEEF && v != 0xDEAD) { nz++; if(fn<0)fn=i; ln=i; } else dead++;
                }
                printf("PCM: nonDEAD=%d dead=%d first@%d last@%d\n", nz, dead, fn, ln);
                if (nz > 100 && pcmfd >= 0) {
                    ftruncate(pcmfd,0); lseek(pcmfd,0,SEEK_SET);
                    long dl = ln + 2, d = 0;
                    while (d < dl) { long c = dl-d; if (c>0x40000)c=0x40000; write(pcmfd,p+d,c); d+=c; }
                    printf("wrote %ld bytes pcm.raw\n", dl);
                }
                munmap(pm, ml);
            }
        }
        printf("final okF=%lld errF=%lld rate=%lld pcmW=%lld pcmOut=%lld pcmLvl=%lld dec=%d\n",
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_errFrmCnt),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_sampleRate),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_UNI_pcm_wptr),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_UNI_PCMOutCnt),
               MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level),
               MApi_AUDIO_GetDecStatus());
        MApi_AUDIO_SetCommand(DECCMD_STOP);
        MApi_AUDIO_ExitAudioSystem();
        close(fd); return 0;
    }

    // ============ UNI path first: DSP tells us where to write ES ============
    printf("== UNI: PLAY + CheckInputRequest ==\n");
    unsigned char ds[128]; memset(ds, 0, sizeof(ds));
    ds[0]=1; ds[1]=1;  // bStart + bConnect
    *(unsigned*)(ds+8)  = argc > 3 ? atoi(argv[3]) : 0;  // eDSPId
    *(unsigned*)(ds+12)=1;  // eSourceType=E_AUDIO_INFO_ATV_IN (only value that opens)
    *(unsigned*)(ds+16)=5;  // eAudFormat MP3
    int did = MApi_AUDIO_OpenDecodeSystem(ds);
    printf("OpenDecodeSystem -> %d\n", did);
    // 2nd DSP commands are 0x10+: PLAYFILE=0x15, PLAY=0x11
    printf("SetDecodeCmd(PLAYFILE=0x15) -> %d\n", MApi_AUDIO_SetDecodeCmd(did, 0x15));
    printf("MMTag -> %d\n", MApi_AUDIO_SetCommAudioInfo(0x11, 1, 0));  // DEC2_MMTag
    MApi_AUDIO_MM_SetInput(1, 0);
    MApi_AUDIO_StartDecode();
    MApi_AUDIO_SendIntrupt(0, 0xE0);
    MApi_AUDIO_SendIntrupt(1, 0xE0);
    usleep(5000);

    // ---- direct ES write to DEC2 phys buffer 0x230000 ----
    if (argc > 2 && !strcmp(argv[2], "direct")) {
        int dm = open("/dev/mem", O_RDWR | O_SYNC);
        void *dm2 = mmap(NULL, 0x40000, PROT_READ|PROT_WRITE, MAP_SHARED, dm, 0x20230000u);
        printf("direct map 0x20230000 -> %p\n", dm2);
        if (dm2 != MAP_FAILED) {
            unsigned char *w = (unsigned char*)dm2;
            long off = 0, lim = st_size < 0x30000 ? st_size : 0x30000;
            while (off < lim) { ssize_t n = read(fd, w+off, lim-off); if (n<=0) break; off+=n; }
            printf("direct wrote %ld bytes\n", off);
            MsOS_FlushMemory();
            for (int i = 0; i < 100; i++) {
                usleep(100000);
                if (i % 10 == 0)
                    printf("t=%d okF=%lld errF=%lld rate=%lld pcmW=%lld pcmOut=%lld pcmLvl=%lld dec=%d\n", i/10,
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_okFrmCnt),
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_errFrmCnt),
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_sampleRate),
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_pcm_wptr),
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_PCMOutCnt),
                           MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_pcmBuf_level),
                           MApi_AUDIO_GetDecStatus());
                if (MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_okFrmCnt) > 0) break;
            }
            MApi_AUDIO_FileEndNotification();
        }
        MApi_AUDIO_SetCommand(DECCMD_STOP);
        MApi_AUDIO_ExitAudioSystem();
        close(fd); return 0;
    }
    int memfd = open("/dev/mem", O_RDWR | O_SYNC);
    int pcmfd = open("/tmp/pcm.raw", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    printf("pcm.raw fd=%d\n", pcmfd);
    unsigned fed = 0;
    int gotReq = 0;
    unsigned lastAddr = 0;
    unsigned long pcmGot = 0;
    for (int i = 0; i < 8000 && fed < (unsigned)st_size; i++) {
        unsigned waddr = 0, wbytes = 0;
        int req = MApi_AUDIO_MM_CheckInputRequest(1, &waddr, &wbytes);  // decoder 2
        if (i % 5 == 0 || waddr != lastAddr)
            printf("t=%d req=%d addr=0x%x bytes=%u fed=%u\n", i/50, req, waddr, wbytes, fed);
        lastAddr = waddr;
        if (!req || !wbytes) { usleep(2000); continue; }
        gotReq = 1;
        // waddr = current DSP write position (advances as we feed)
        unsigned bufsize = (unsigned)uniSize ? (unsigned)uniSize : 0x20000;
        unsigned chunk = wbytes;
        if (fed + chunk > (unsigned)st_size) chunk = (unsigned)st_size - fed;
        if (chunk > 0x8000) chunk = 0x8000;
        unsigned wpos = waddr;
        ssize_t n;
        if (wpos < 0x10000000) {
            unsigned pbase = wpos & ~0xFFFFu;
            unsigned poff = wpos - pbase;
            size_t mlen = 0x10000 + poff + chunk;
            void *m = mmap(NULL, mlen, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, pbase);
            if (m == MAP_FAILED) { printf("mmap fail 0x%x\n", wpos); break; }
            n = read(fd, (unsigned char*)m + poff, chunk);
            munmap(m, mlen);
        } else {
            n = read(fd, (unsigned char*)(unsigned)wpos, chunk);
            if (n <= 0) { printf("va write fail errno=%d addr=0x%x\n", errno, wpos); break; }
        }
        if (n <= 0) break;
        fed += n;
        // report ring write offset (not absolute addr)
        MApi_AUDIO_SetCommAudioInfo(INFO_Set_UNI_ES_Wptr, fed % bufsize, 0);
        MsOS_FlushMemory();
        // track PCM write progress (ADEC2 = our opened decoder)
        if (i % 25 == 0) {
            printf("  A2 pcmW=%lld pcmOut=%lld pcmLvl=%lld okF=%lld errF=%lld rate=%lld | A1 pcmOut=%lld\n",
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_pcm_wptr),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_PCMOutCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_pcmBuf_level),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_okFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_errFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_sampleRate),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_UNI_PCMOutCnt));
        }
    }
    printf("UNI fed=%u gotReq=%d\n", fed, gotReq);
    if (fed > 0) MApi_AUDIO_FileEndNotification();

    // dump UNI_PCM buffer: is the decoder producing PCM?
    long long pcmBase = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_PCM_Base);
    long long pcmSize = MApi_AUDIO_GetCommAudioInfo(INFO_Get_UNI_PCM_Size);
    printf("UNI_PCM base=0x%llx size=0x%llx\n", pcmBase, pcmSize);
    if (pcmBase && pcmSize) {
        size_t mapLen = pcmSize > 0x800000 ? 0x800000 : (size_t)pcmSize;
        void *pm = mmap(NULL, mapLen, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, (unsigned)pcmBase + 0x20000000u);
        if (pm != MAP_FAILED) {
            unsigned char *pb = (unsigned char*)pm;
            int nz = 0, firstNz = -1, lastNz = -1;
            for (long i = 0; i < (long)mapLen - 1; i += 2) {
                if (pb[i] || pb[i+1]) { nz++; if (firstNz < 0) firstNz = i; lastNz = i; }
            }
            printf("PCM nonzero samples=%d first@%d last@%d\n", nz, firstNz, lastNz);
            // dump [0, lastNz+2) to pcm.raw for playback test
            if (lastNz >= 0 && pcmfd >= 0) {
                long dumpLen = lastNz + 2;
                // write in chunks (mapLen may exceed)
                long done2 = 0;
                while (done2 < dumpLen) {
                    long c = dumpLen - done2; if (c > 0x40000) c = 0x40000;
                    write(pcmfd, pb + done2, c);
                    done2 += c;
                }
                printf("dumped %ld bytes to pcm.raw\n", dumpLen);
            }
            if (firstNz >= 0) {
                long sum = 0; int cnt = 0;
                for (long i = firstNz; i < firstNz + 0x8000 && i+1 < (long)mapLen; i += 2) {
                    short s = *(short*)(pb+i); sum += s<0?-s:s; cnt++;
                }
                printf("PCM avg abs=%ld\n", cnt? sum/cnt : 0);
            }
            munmap(pm, mapLen);
        } else printf("pcm mmap fail\n");
    }

    // poll decode-done / PCM out level
    for (int i = 0; i < 50; i++) {
        usleep(100000);
        unsigned daddr = 0, dbytes = 0;
        int ddone = MApi_AUDIO_UNI_CheckDecodeDone(&daddr, &dbytes);
        unsigned pcmLvl = MApi_AUDIO_UNI_Get_OutPCMLevel();
        if (ddone && dbytes) MApi_AUDIO_UNI_SetOutput(dbytes);
        if (i % 10 == 0)
            printf("st t=%d decStatus=%d | A2 pcmOut=%lld pcmLvl=%lld okF=%lld errF=%lld rate=%lld pcmW=%lld | UNI done=%d daddr=0x%x dbytes=%u outLvl=%u\n",
                   i/10, MApi_AUDIO_GetDecStatus(),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_PCMOutCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_pcmBuf_level),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_okFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_errFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_sampleRate),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC2_UNI_pcm_wptr),
                   ddone, daddr, dbytes, pcmLvl);
        if (i % 10 == 0) printf("   MMplayDone=%u\n", MApi_AUDIO_MM_CheckPlayDone(1));
    }

    // second PCM scan AFTER decode had time to run: did DSP write real samples?
    if (pcmBase && pcmSize) {
        size_t mapLen2 = pcmSize > 0x800000 ? 0x800000 : (size_t)pcmSize;
        void *pm2 = mmap(NULL, mapLen2, PROT_READ|PROT_WRITE, MAP_SHARED, memfd, (unsigned)pcmBase + 0x20000000u);
        if (pm2 != MAP_FAILED) {
            unsigned char *pb2 = (unsigned char*)pm2;
            int nz2 = 0, dead = 0, firstNz2 = -1, lastNz2 = -1;
            for (long i = 0; i < (long)mapLen2 - 1; i += 2) {
                unsigned short v = *(unsigned short*)(pb2+i);
                if (v != 0xBEEF && v != 0xDEAD) { nz2++; if (firstNz2<0) firstNz2=i; lastNz2=i; }
                else dead++;
            }
            printf("PCM2: nonDEAD=%d dead=%d first@%d last@%d\n", nz2, dead, firstNz2, lastNz2);
            if (nz2 > 100 && pcmfd >= 0) {
                // rewrite pcm.raw with post-decode content
                ftruncate(pcmfd, 0); lseek(pcmfd, 0, SEEK_SET);
                long dl = lastNz2 + 2;
                long d2 = 0;
                while (d2 < dl) { long c = dl - d2; if (c > 0x40000) c = 0x40000;
                    write(pcmfd, pb2 + d2, c); d2 += c; }
                printf("rewrote %ld bytes\n", dl);
            }
            munmap(pm2, mapLen2);
        }
    }
    MApi_AUDIO_SetCommand(DECCMD_STOP);
    if (fed >= (unsigned)st_size) { MApi_AUDIO_ExitAudioSystem(); close(fd); return 0; }

    // ============ MM2 AES fallback ============
    printf("== PLAYMM_FILE2 ==\n");
    MApi_AUDIO_SetCommand(DECCMD_PLAYMM_FILE2);
    usleep(5000);

    // ES buffer addresses are likely physical: try mmap via /dev/mem
    if (memfd < 0) memfd = open("/dev/mem", O_RDWR | O_SYNC);
    printf("open /dev/mem -> %d\n", memfd);
    unsigned cand[2] = { aes.aes_base_addr, (unsigned)uniBase };
    for (int c = 0; c < 2; c++) {
        unsigned base = cand[c];
        if (!base) continue;
        void *m = mmap(NULL, 0x20000, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, base);
        printf("mmap phys 0x%x -> %p (errno %d)\n", base, m, m == MAP_FAILED ? errno : 0);
        if (m == MAP_FAILED) continue;
        // test write
        volatile unsigned char *t = (volatile unsigned char *)m;
        unsigned char old = *t;
        *t = old;
        printf("access ok at 0x%x (old=0x%02x)\n", base, old);
        munmap(m, 0x20000);
    }

    // write ES data into whichever mapping works
    unsigned esBase = aes.aes_base_addr;
    void *em = mmap(NULL, 0x20000, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, esBase);
    unsigned char *w = (unsigned char *)em;
    printf("es map 0x%x -> %p\n", esBase, em);
    long off = 0;
    long tosend = st_size < (long)aes.aes_BufSize ? st_size : (long)aes.aes_BufSize - 0x100;
    if (tosend > 0x10000) tosend = 0x10000;
    while (off < tosend) {
        ssize_t n = read(fd, w + off, tosend - off);
        if (n <= 0) { printf("read fail off=%ld errno=%d\n", off, errno); break; }
        off += n;
    }
    printf("wrote %ld bytes\n", off);
    // DSP reads physical memory directly: flush CPU dcache so it sees our data
    MsOS_FlushMemory();
    printf("dcache flushed\n");

    printf("== inputAesFinished ==\n");
    r = MApi_AUDIO_MM2_inputAesFinished(AU_DEC_ID1, (unsigned)off, 0, 0);
    printf("inputAesFinished -> %d\n", r);

    // stream the rest of the file as the DSP frees ES space
    fed = off;
    for (int i = 0; i < 300 && fed < (unsigned)st_size; i++) {
        usleep(20000);
        AES_INFO a2; memset(&a2, 0, sizeof(a2));
        MApi_AUDIO_MM2_checkAesInfo(AU_DEC_ID1, &a2);
        if (i % 25 == 0)
            printf("t=%d fed=%u rd=0x%x wr=0x%x free=0x%x lvl=%u decStatus=%d pcmOut=%lld pcmW=%lld pcmLvl=%lld okF=%lld errF=%lld rate=%lld\n",
                   i/50, fed, a2.aes_read_addr, a2.aes_write_addr,
                   a2.aes_freeSpace, a2.aes_level, MApi_AUDIO_GetDecStatus(),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_UNI_PCMOutCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_UNI_pcm_wptr),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_pcmBuf_level),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_okFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_errFrmCnt),
                   MApi_AUDIO_GetCommAudioInfo(INFO_ADEC1_sampleRate));
        // wrap-around ring: keep write ptr inside [base,end)
        unsigned wpos = a2.aes_write_addr;
        unsigned bsz = a2.aes_BufSize ? a2.aes_BufSize : 0x20000;
        unsigned used = (wpos - a2.aes_base_addr) % bsz;
        unsigned space = bsz - used;
        if (a2.aes_freeSpace && a2.aes_freeSpace < space) space = a2.aes_freeSpace;
        if (space > 0x8000) space = 0x8000;
        if (space < 0x400 || fed >= (unsigned)st_size) continue;
        unsigned chunk = space;
        if (fed + chunk > (unsigned)st_size) chunk = (unsigned)st_size - fed;
        // write at wpos (physical)
        unsigned phys = a2.aes_base_addr + ((wpos - a2.aes_base_addr) % bsz);
        // our es map is at aes_base_addr offset 0; compute offset within map
        unsigned moff = (phys - aes.aes_base_addr) % 0x20000;
        ssize_t n = read(fd, w + moff, chunk);
        if (n <= 0) break;
        fed += n;
        MsOS_FlushMemory();
        MApi_AUDIO_MM2_inputAesFinished(AU_DEC_ID1, fed, 0, 0);
    }
    printf("total fed=%u / %ld\n", fed, st_size);

    MApi_AUDIO_SetCommand(DECCMD_STOP);
    MApi_AUDIO_ExitAudioSystem();
    close(fd);
    return 0;
}
