/*
 * v2probe - non-destructive VDEC V2 ABI audit for CHiQ U43H7L (m7322).
 *
 * This intentionally does not acquire a VDEC stream, map a physical range,
 * initialise a decoder, or touch a frame owned by TVOS/MMPlayerService.
 * Those operations require a proven CMA allocation and ownership contract.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "MsTypes.h"
#include "apiVDEC_EX.h"
#include "apiVDEC_EX_v2.h"

extern MS_BOOL MsOS_Init(void);
extern MS_U32 UtopiaInit(void);

/*
 * libapiVDEC's _MApi_VDEC_EX_V2_GetNextDispFrame() and ReleaseFrame()
 * access this packed wire form. It differs from the SDK C layout because
 * the vendor library stores the two enum fields without natural alignment.
 * Do not use this definition to manufacture a frame: it is only valid for a
 * descriptor returned by the same independently-owned VDEC stream.
 */
struct v2_dispframe_wire {
    uint32_t luma_pa;
    uint32_t chroma_pa;
    uint32_t timestamp;
    uint32_t id_low;
    uint32_t id_high;
    uint16_t pitch;
    uint16_t width;
    uint16_t height;
    uint32_t frame_type;
    uint32_t field_type;
    uint32_t private_data;
    uint32_t queue_index;
} __attribute__((packed));

_Static_assert(sizeof(struct v2_dispframe_wire) == 42,
               "VDEC V2 frame wire size changed");
_Static_assert(offsetof(struct v2_dispframe_wire, private_data) == 34,
               "VDEC V2 private-data offset changed");
_Static_assert(offsetof(struct v2_dispframe_wire, queue_index) == 38,
               "VDEC V2 queue-index offset changed");

static void usage(const char *argv0)
{
    printf("Usage: %s [--utopia-smoke]\n", argv0);
    puts("Default mode is offline ABI reporting only.");
    puts("--utopia-smoke calls only MsOS_Init and UtopiaInit; it does not open or acquire VDEC.");
}

int main(int argc, char **argv)
{
    int smoke = 0;

    if (argc == 2 && strcmp(argv[1], "--utopia-smoke") == 0)
        smoke = 1;
    else if (argc != 1) {
        usage(argv[0]);
        return 2;
    }

    puts("== VDEC V2 ABI audit ==");
    printf("SDK VDEC_EX_V2_StreamId size: %u\n",
           (unsigned)sizeof(VDEC_EX_V2_StreamId));
    printf("SDK VDEC_EX_V2_DispFrame size: %u\n",
           (unsigned)sizeof(VDEC_EX_V2_DispFrame));
    printf("Recovered V2 descriptor wire size: %u\n",
           (unsigned)sizeof(struct v2_dispframe_wire));
    puts("Recovered ownership fields: private_data@34, queue_index@38.");
    puts("No physical mapping, stream acquisition, decoder initialisation, or frame release was requested.");

    if (!smoke)
        return 0;

    printf("MsOS_Init -> %s\n", MsOS_Init() ? "TRUE" : "FALSE");
    printf("UtopiaInit -> 0x%x\n", UtopiaInit());
    puts("Utopia smoke test completed without opening a VDEC instance.");
    return 0;
}
