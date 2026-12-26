#ifndef MSOMX_H
#define MSOMX_H

#include <stdint.h>

/* Minimal OpenMAX IL 1.1.2 ABI definitions for the MStar OMX core.
 * Layout checked against the 32-bit ARM component implementation:
 * OMX_COMPONENTTYPE=88, OMX_BUFFERHEADERTYPE=80,
 * OMX_PARAM_PORTDEFINITIONTYPE=96. */

typedef uint32_t OMX_U32;
typedef int32_t OMX_S32;
typedef uint8_t OMX_U8;
typedef unsigned long long OMX_U64;
typedef signed long long OMX_S64;
typedef OMX_S64 OMX_TICKS;
typedef void *OMX_PTR;
typedef void *OMX_HANDLETYPE;
typedef char *OMX_STRING;
typedef uint32_t OMX_BOOL;
typedef uint32_t OMX_IN;
typedef uint32_t OMX_OUT;
typedef uint32_t OMX_INOUT;

#define OMX_TRUE 1U
#define OMX_FALSE 0U
#define OMX_VERSION 0x00020101U

typedef union OMX_VERSIONTYPE {
    struct {
        OMX_U8 nVersionMajor;
        OMX_U8 nVersionMinor;
        OMX_U8 nRevision;
        OMX_U8 nStep;
    } s;
    OMX_U32 nVersion;
} OMX_VERSIONTYPE;

typedef enum OMX_ERRORTYPE {
    OMX_ErrorNone = 0,
    OMX_ErrorBadParameter = (OMX_S32)0x80001005,
    OMX_ErrorInvalidState = (OMX_S32)0x8000100A,
    OMX_ErrorNoMore = (OMX_S32)0x8000100E,
    OMX_ErrorNotReady = (OMX_S32)0x80001010,
    OMX_ErrorIncorrectStateOperation = (OMX_S32)0x80001018,
    OMX_ErrorUnsupportedIndex = (OMX_S32)0x8000101A,
    OMX_ErrorBadPortIndex = (OMX_S32)0x8000101B
} OMX_ERRORTYPE;

typedef enum OMX_COMMANDTYPE {
    OMX_CommandStateSet = 0,
    OMX_CommandFlush = 1,
    OMX_CommandPortDisable = 2,
    OMX_CommandPortEnable = 3,
    OMX_CommandMarkBuffer = 4
} OMX_COMMANDTYPE;

typedef enum OMX_STATETYPE {
    OMX_StateInvalid = 0,
    OMX_StateLoaded = 1,
    OMX_StateIdle = 2,
    OMX_StateExecuting = 3,
    OMX_StatePause = 4,
    OMX_StateWaitForResources = 5
} OMX_STATETYPE;

typedef enum OMX_EVENTTYPE {
    OMX_EventCmdComplete = 0,
    OMX_EventError = 1,
    OMX_EventMark = 2,
    OMX_EventPortSettingsChanged = 3,
    OMX_EventBufferFlag = 4,
    OMX_EventResourcesAcquired = 5,
    OMX_EventComponentResumed = 6,
    OMX_EventDynamicResourcesAvailable = 7,
    OMX_EventPortFormatDetected = 8
} OMX_EVENTTYPE;

typedef enum OMX_DIRTYPE {
    OMX_DirInput = 0,
    OMX_DirOutput = 1
} OMX_DIRTYPE;

typedef enum OMX_PORTDOMAINTYPE {
    OMX_PortDomainAudio = 0,
    OMX_PortDomainVideo = 1,
    OMX_PortDomainImage = 2,
    OMX_PortDomainOther = 3
} OMX_PORTDOMAINTYPE;

typedef enum OMX_COLOR_FORMATTYPE {
    OMX_COLOR_FormatUnused = 0,
    OMX_COLOR_FormatYUV420Planar = 19,
    OMX_COLOR_FormatYUV420SemiPlanar = 21
} OMX_COLOR_FORMATTYPE;

typedef enum OMX_VIDEO_CODINGTYPE {
    OMX_VIDEO_CodingUnused = 0,
    OMX_VIDEO_CodingAutoDetect = 1,
    OMX_VIDEO_CodingMPEG2 = 2,
    OMX_VIDEO_CodingH263 = 3,
    OMX_VIDEO_CodingMPEG4 = 4,
    OMX_VIDEO_CodingWMV = 5,
    OMX_VIDEO_CodingRV = 6,
    OMX_VIDEO_CodingAVC = 7,
    OMX_VIDEO_CodingMJPEG = 8
} OMX_VIDEO_CODINGTYPE;

typedef enum OMX_INDEXTYPE {
    OMX_IndexParamPortDefinition = 0x02000001,
    OMX_IndexParamVideoPortFormat = 0x0600000D
} OMX_INDEXTYPE;

typedef struct OMX_VIDEO_PORTDEFINITIONTYPE {
    OMX_STRING cMIMEType;
    OMX_PTR pNativeRender;
    OMX_U32 nFrameWidth;
    OMX_U32 nFrameHeight;
    OMX_S32 nStride;
    OMX_U32 nSliceHeight;
    OMX_U32 nBitrate;
    OMX_U32 xFramerate;
    OMX_BOOL bFlagErrorConcealment;
    OMX_VIDEO_CODINGTYPE eCompressionFormat;
    OMX_COLOR_FORMATTYPE eColorFormat;
    OMX_PTR pNativeWindow;
} OMX_VIDEO_PORTDEFINITIONTYPE;

typedef struct OMX_AUDIO_PORTDEFINITIONTYPE {
    OMX_STRING cMIMEType;
    OMX_PTR pNativeRender;
    OMX_BOOL bFlagErrorConcealment;
    OMX_U32 eEncoding;
} OMX_AUDIO_PORTDEFINITIONTYPE;

typedef struct OMX_IMAGE_PORTDEFINITIONTYPE {
    OMX_STRING cMIMEType;
    OMX_PTR pNativeRender;
    OMX_U32 nFrameWidth;
    OMX_U32 nFrameHeight;
    OMX_S32 nStride;
    OMX_U32 nSliceHeight;
    OMX_BOOL bFlagErrorConcealment;
    OMX_U32 eCompressionFormat;
    OMX_COLOR_FORMATTYPE eColorFormat;
    OMX_PTR pNativeWindow;
} OMX_IMAGE_PORTDEFINITIONTYPE;

typedef struct OMX_OTHER_PORTDEFINITIONTYPE {
    OMX_U32 eFormat;
} OMX_OTHER_PORTDEFINITIONTYPE;

typedef struct OMX_PARAM_PORTDEFINITIONTYPE {
    OMX_U32 nSize;
    OMX_VERSIONTYPE nVersion;
    OMX_U32 nPortIndex;
    OMX_DIRTYPE eDir;
    OMX_U32 nBufferCountActual;
    OMX_U32 nBufferCountMin;
    OMX_U32 nBufferSize;
    OMX_BOOL bEnabled;
    OMX_BOOL bPopulated;
    OMX_PORTDOMAINTYPE eDomain;
    union {
        OMX_AUDIO_PORTDEFINITIONTYPE audio;
        OMX_VIDEO_PORTDEFINITIONTYPE video;
        OMX_IMAGE_PORTDEFINITIONTYPE image;
        OMX_OTHER_PORTDEFINITIONTYPE other;
    } format;
    OMX_BOOL bBuffersContiguous;
    OMX_U32 nBufferAlignment;
} OMX_PARAM_PORTDEFINITIONTYPE;

#define OMX_BUFFERFLAG_EOS 0x00000001U
#define OMX_BUFFERFLAG_STARTTIME 0x00000002U
#define OMX_BUFFERFLAG_DECODEONLY 0x00000004U
#define OMX_BUFFERFLAG_DATACORRUPT 0x00000008U
#define OMX_BUFFERFLAG_ENDOFFRAME 0x00000010U
#define OMX_BUFFERFLAG_SYNCFRAME 0x00000020U
#define OMX_BUFFERFLAG_EXTRADATA 0x00000040U
#define OMX_BUFFERFLAG_CODECCONFIG 0x00000080U

typedef struct OMX_BUFFERHEADERTYPE {
    OMX_U32 nSize;
    OMX_VERSIONTYPE nVersion;
    OMX_U8 *pBuffer;
    OMX_U32 nAllocLen;
    OMX_U32 nFilledLen;
    OMX_U32 nOffset;
    OMX_PTR pAppPrivate;
    OMX_PTR pPlatformPrivate;
    OMX_PTR pInputPortPrivate;
    OMX_PTR pOutputPortPrivate;
    OMX_HANDLETYPE hMarkTargetComponent;
    OMX_PTR pMarkData;
    OMX_U32 nTickCount;
    OMX_TICKS nTimeStamp;
    OMX_U32 nFlags;
    OMX_U32 nOutputPortIndex;
    OMX_U32 nInputPortIndex;
} OMX_BUFFERHEADERTYPE;

struct OMX_COMPONENTTYPE;
typedef struct OMX_COMPONENTTYPE OMX_COMPONENTTYPE;

typedef struct OMX_CALLBACKTYPE {
    OMX_ERRORTYPE (*EventHandler)(OMX_HANDLETYPE, OMX_PTR, OMX_EVENTTYPE,
                                  OMX_U32, OMX_U32, OMX_PTR);
    OMX_ERRORTYPE (*EmptyBufferDone)(OMX_HANDLETYPE, OMX_PTR,
                                     OMX_BUFFERHEADERTYPE *);
    OMX_ERRORTYPE (*FillBufferDone)(OMX_HANDLETYPE, OMX_PTR,
                                    OMX_BUFFERHEADERTYPE *);
} OMX_CALLBACKTYPE;

struct OMX_COMPONENTTYPE {
    OMX_U32 nSize;
    OMX_VERSIONTYPE nVersion;
    OMX_PTR pComponentPrivate;
    OMX_PTR pApplicationPrivate;
    OMX_ERRORTYPE (*GetComponentVersion)(OMX_HANDLETYPE, OMX_STRING,
                                         OMX_VERSIONTYPE *, OMX_VERSIONTYPE *,
                                         OMX_PTR *);
    OMX_ERRORTYPE (*SendCommand)(OMX_HANDLETYPE, OMX_COMMANDTYPE, OMX_U32,
                                 OMX_PTR);
    OMX_ERRORTYPE (*GetParameter)(OMX_HANDLETYPE, OMX_INDEXTYPE, OMX_PTR);
    OMX_ERRORTYPE (*SetParameter)(OMX_HANDLETYPE, OMX_INDEXTYPE, OMX_PTR);
    OMX_ERRORTYPE (*GetConfig)(OMX_HANDLETYPE, OMX_INDEXTYPE, OMX_PTR);
    OMX_ERRORTYPE (*SetConfig)(OMX_HANDLETYPE, OMX_INDEXTYPE, OMX_PTR);
    OMX_ERRORTYPE (*GetExtensionIndex)(OMX_HANDLETYPE, OMX_STRING,
                                       OMX_INDEXTYPE *);
    OMX_ERRORTYPE (*GetState)(OMX_HANDLETYPE, OMX_STATETYPE *);
    OMX_ERRORTYPE (*ComponentTunnelRequest)(OMX_HANDLETYPE, OMX_U32,
                                            OMX_HANDLETYPE, OMX_U32,
                                            OMX_PTR, OMX_PTR);
    OMX_ERRORTYPE (*UseBuffer)(OMX_HANDLETYPE, OMX_BUFFERHEADERTYPE **,
                               OMX_U32, OMX_PTR, OMX_U32, OMX_U8 *);
    OMX_ERRORTYPE (*AllocateBuffer)(OMX_HANDLETYPE, OMX_BUFFERHEADERTYPE **,
                                    OMX_U32, OMX_PTR, OMX_U32);
    OMX_ERRORTYPE (*FreeBuffer)(OMX_HANDLETYPE, OMX_U32,
                                OMX_BUFFERHEADERTYPE *);
    OMX_ERRORTYPE (*EmptyThisBuffer)(OMX_HANDLETYPE, OMX_BUFFERHEADERTYPE *);
    OMX_ERRORTYPE (*FillThisBuffer)(OMX_HANDLETYPE, OMX_BUFFERHEADERTYPE *);
    OMX_ERRORTYPE (*SetCallbacks)(OMX_HANDLETYPE, OMX_CALLBACKTYPE *, OMX_PTR);
    OMX_ERRORTYPE (*ComponentDeInit)(OMX_HANDLETYPE);
    OMX_ERRORTYPE (*UseEGLImage)(OMX_HANDLETYPE, OMX_BUFFERHEADERTYPE **,
                                 OMX_U32, OMX_PTR, OMX_PTR);
    OMX_ERRORTYPE (*ComponentRoleEnum)(OMX_HANDLETYPE, OMX_STRING, OMX_U32);
};

typedef OMX_ERRORTYPE (*OMX_Init_fn)(void);
typedef OMX_ERRORTYPE (*OMX_Deinit_fn)(void);
typedef OMX_ERRORTYPE (*OMX_ComponentNameEnum_fn)(OMX_STRING, OMX_U32, OMX_U32);
typedef OMX_ERRORTYPE (*OMX_GetHandle_fn)(OMX_HANDLETYPE *, OMX_STRING, OMX_PTR,
                                          OMX_CALLBACKTYPE *);
typedef OMX_ERRORTYPE (*OMX_FreeHandle_fn)(OMX_HANDLETYPE);

#endif
