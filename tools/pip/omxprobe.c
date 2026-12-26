#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include "msomx.h"

typedef struct {
    void *lib;
    OMX_Init_fn OMX_Init;
    OMX_Deinit_fn OMX_Deinit;
    OMX_ComponentNameEnum_fn OMX_ComponentNameEnum;
    OMX_GetHandle_fn OMX_GetHandle;
    OMX_FreeHandle_fn OMX_FreeHandle;
    OMX_HANDLETYPE comp;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    unsigned state_done;
    unsigned fill_count;
    unsigned empty_count;
    unsigned event_count;
    unsigned error_count;
    unsigned settings_changed;
    OMX_BUFFERHEADERTYPE *fillq[32];
    unsigned fillq_head;
    unsigned fillq_tail;
    OMX_BUFFERHEADERTYPE *infree[16];
    unsigned infree_head;
    unsigned infree_tail;
} omx_ctx;

static omx_ctx g;

static unsigned long long monotonic_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

static void qpush_fill(OMX_BUFFERHEADERTYPE *b) {
    unsigned next = (g.fillq_tail + 1) % 32;
    if (next != g.fillq_head) {
        g.fillq[g.fillq_tail] = b;
        g.fillq_tail = next;
    }
}

static OMX_BUFFERHEADERTYPE *qpop_fill(void) {
    OMX_BUFFERHEADERTYPE *b = NULL;
    if (g.fillq_head != g.fillq_tail) {
        b = g.fillq[g.fillq_head];
        g.fillq_head = (g.fillq_head + 1) % 32;
    }
    return b;
}

static void qpush_infree(OMX_BUFFERHEADERTYPE *b) {
    unsigned next = (g.infree_tail + 1) % 16;
    if (next != g.infree_head) {
        g.infree[g.infree_tail] = b;
        g.infree_tail = next;
    }
}

static OMX_BUFFERHEADERTYPE *qpop_infree(void) {
    OMX_BUFFERHEADERTYPE *b = NULL;
    if (g.infree_head != g.infree_tail) {
        b = g.infree[g.infree_head];
        g.infree_head = (g.infree_head + 1) % 16;
    }
    return b;
}

static OMX_ERRORTYPE cb_event(OMX_HANDLETYPE comp, OMX_PTR app,
                              OMX_EVENTTYPE event, OMX_U32 data1,
                              OMX_U32 data2, OMX_PTR event_data) {
    (void)comp; (void)app; (void)event_data;
    pthread_mutex_lock(&g.lock);
    g.event_count++;
    printf("event %u: type=%u data1=0x%x data2=0x%x\n", g.event_count,
           (unsigned)event, (unsigned)data1, (unsigned)data2);
    if (event == OMX_EventCmdComplete && data1 == OMX_CommandStateSet) {
        g.state_done = data2;
        pthread_cond_broadcast(&g.cond);
    } else if (event == OMX_EventCmdComplete) {
        pthread_cond_broadcast(&g.cond);
    } else if (event == OMX_EventError) {
        g.error_count++;
    } else if (event == OMX_EventPortSettingsChanged) {
        g.settings_changed++;
    }
    pthread_mutex_unlock(&g.lock);
    return OMX_ErrorNone;
}

static OMX_ERRORTYPE cb_empty_done(OMX_HANDLETYPE comp, OMX_PTR app,
                                   OMX_BUFFERHEADERTYPE *buf) {
    (void)comp; (void)app;
    pthread_mutex_lock(&g.lock);
    g.empty_count++;
    printf("empty-done #%u len=%u flags=0x%x\n", g.empty_count,
           (unsigned)buf->nFilledLen, (unsigned)buf->nFlags);
    qpush_infree(buf);
    pthread_cond_broadcast(&g.cond);
    pthread_mutex_unlock(&g.lock);
    return OMX_ErrorNone;
}

static OMX_ERRORTYPE cb_fill_done(OMX_HANDLETYPE comp, OMX_PTR app,
                                  OMX_BUFFERHEADERTYPE *buf) {
    (void)comp; (void)app;
    pthread_mutex_lock(&g.lock);
    g.fill_count++;
    printf("fill-done #%u len=%u alloc=%u off=%u flags=0x%x ts=%lld\n",
           g.fill_count, (unsigned)buf->nFilledLen, (unsigned)buf->nAllocLen,
           (unsigned)buf->nOffset, (unsigned)buf->nFlags,
           (long long)buf->nTimeStamp);
    qpush_fill(buf);
    pthread_cond_broadcast(&g.cond);
    pthread_mutex_unlock(&g.lock);
    return OMX_ErrorNone;
}

static unsigned parse_u32(const char *s) {
    unsigned v = 0;
    if (!s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s) {
        unsigned digit;
        if (*s >= '0' && *s <= '9') digit = (unsigned)(*s - '0');
        else if (*s >= 'a' && *s <= 'f') digit = (unsigned)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F') digit = (unsigned)(*s - 'A' + 10);
        else break;
        v = v * 16U + digit;
        s++;
    }
    return v;
}

static unsigned parse_u32_dec(const char *s) {
    unsigned v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10U + (unsigned)(*s - '0');
        s++;
    }
    return v;
}

static int load_omx(void) {
    memset(&g, 0, sizeof(g));
    pthread_mutex_init(&g.lock, NULL);
    pthread_cond_init(&g.cond, NULL);
    g.lib = dlopen("libOMX.MStar.so", RTLD_LAZY | RTLD_GLOBAL);
    if (!g.lib) {
        fprintf(stderr, "dlopen libOMX.MStar.so failed: %s\n", dlerror());
        return -1;
    }
    g.OMX_Init = (OMX_Init_fn)dlsym(g.lib, "OMX_Init");
    g.OMX_Deinit = (OMX_Deinit_fn)dlsym(g.lib, "OMX_Deinit");
    g.OMX_ComponentNameEnum = (OMX_ComponentNameEnum_fn)dlsym(g.lib, "OMX_ComponentNameEnum");
    g.OMX_GetHandle = (OMX_GetHandle_fn)dlsym(g.lib, "OMX_GetHandle");
    g.OMX_FreeHandle = (OMX_FreeHandle_fn)dlsym(g.lib, "OMX_FreeHandle");
    if (!g.OMX_Init || !g.OMX_Deinit || !g.OMX_ComponentNameEnum ||
        !g.OMX_GetHandle || !g.OMX_FreeHandle) {
        fprintf(stderr, "missing OMX symbols\n");
        return -1;
    }
    return 0;
}

static void dump_portdef(const char *tag, OMX_PARAM_PORTDEFINITIONTYPE *p) {
    printf("%s: port=%u dir=%u count=%u min=%u size=%u enabled=%u populated=%u domain=%u align=%u\n",
           tag, (unsigned)p->nPortIndex, (unsigned)p->eDir,
           (unsigned)p->nBufferCountActual, (unsigned)p->nBufferCountMin,
           (unsigned)p->nBufferSize, (unsigned)p->bEnabled,
           (unsigned)p->bPopulated, (unsigned)p->eDomain,
           (unsigned)p->nBufferAlignment);
    if (p->eDomain == OMX_PortDomainVideo) {
        printf("%s video: %ux%u stride=%d slice=%u bitrate=%u fps_q16=%u coding=%u color=%u mime=%s\n",
               tag, (unsigned)p->format.video.nFrameWidth,
               (unsigned)p->format.video.nFrameHeight,
               (int)p->format.video.nStride,
               (unsigned)p->format.video.nSliceHeight,
               (unsigned)p->format.video.nBitrate,
               (unsigned)p->format.video.xFramerate,
               (unsigned)p->format.video.eCompressionFormat,
               (unsigned)p->format.video.eColorFormat,
               p->format.video.cMIMEType ? p->format.video.cMIMEType : "(null)");
    }
}

static void init_portdef(OMX_PARAM_PORTDEFINITIONTYPE *p, OMX_U32 port) {
    memset(p, 0, sizeof(*p));
    p->nSize = sizeof(*p);
    p->nVersion.nVersion = OMX_VERSION;
    p->nPortIndex = port;
}

static OMX_ERRORTYPE get_portdef(OMX_U32 port, OMX_PARAM_PORTDEFINITIONTYPE *p) {
    init_portdef(p, port);
    return ((OMX_COMPONENTTYPE *)g.comp)->GetParameter(g.comp, OMX_IndexParamPortDefinition, p);
}


static int wait_state(OMX_U32 wanted, int timeout_ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g.lock);
    while (g.state_done != wanted && !g.error_count) {
        if (pthread_cond_timedwait(&g.cond, &g.lock, &ts) != 0) {
            pthread_mutex_unlock(&g.lock);
            return -1;
        }
    }
    int rc = (g.state_done == wanted) ? 0 : -2;
    pthread_mutex_unlock(&g.lock);
    return rc;
}

static int wait_input_free(OMX_BUFFERHEADERTYPE **out, int timeout_ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g.lock);
    for (;;) {
        *out = qpop_infree();
        if (*out || g.error_count) break;
        if (pthread_cond_timedwait(&g.cond, &g.lock, &ts) != 0) break;
    }
    pthread_mutex_unlock(&g.lock);
    return *out ? 0 : -1;
}

typedef struct {
    unsigned char *data;
    size_t size;
} au_t;

typedef struct {
    au_t *au;
    size_t count;
} au_list;

static int split_simple_annexb(unsigned char *d, size_t n, au_list *out) {
    size_t *pos = malloc((n / 4 + 16) * sizeof(size_t));
    unsigned char *typ = malloc(n / 4 + 16);
    size_t nal_count = 0, i = 0;
    if (!pos || !typ) return -1;
    while (i + 4 < n) {
        size_t sc = 0;
        if (d[i] == 0 && d[i+1] == 0 && d[i+2] == 1) sc = 3;
        else if (d[i] == 0 && d[i+1] == 0 && d[i+2] == 0 && d[i+3] == 1) sc = 4;
        if (sc && i + sc < n) {
            pos[nal_count] = i;
            typ[nal_count] = d[i+sc] & 31;
            nal_count++;
            i += sc;
        } else {
            i++;
        }
    }
    if (!nal_count) { free(pos); free(typ); return -1; }
    size_t maxau = nal_count + 1;
    out->au = calloc(maxau, sizeof(au_t));
    if (!out->au) { free(pos); free(typ); return -1; }
    out->count = 0;

    size_t first_vcl = (size_t)-1;
    for (i = 0; i < nal_count; i++) {
        if (typ[i] == 1 || typ[i] == 5) { first_vcl = i; break; }
    }
    if (first_vcl == (size_t)-1) { free(pos); free(typ); free(out->au); return -1; }

    /* This deliberately supports the common one-VCL-NAL-per-frame Annex-B
       streams used by the probe. Multi-slice/frame packing is future work. */
    size_t first_end = (first_vcl + 1 < nal_count) ? pos[first_vcl + 1] : n;
    out->au[out->count].data = d;
    out->au[out->count].size = first_end;
    out->count++;
    for (i = first_vcl + 1; i < nal_count; i++) {
        if (typ[i] != 1 && typ[i] != 5) continue;
        size_t end = (i + 1 < nal_count) ? pos[i + 1] : n;
        /* Keep intervening SPS/PPS and SEI with the next picture. */
        out->au[out->count].data = d + first_end;
        out->au[out->count].size = end - first_end;
        first_end = end;
        out->count++;
    }
    printf("annexb: nals=%u access-units=%u first-au=%u bytes\n",
           (unsigned)nal_count, (unsigned)out->count, (unsigned)out->au[0].size);
    free(pos);
    free(typ);
    return out->count ? 0 : -1;
}

static unsigned plane_mean(const unsigned char *p, size_t len) {
    unsigned int sum = 0;
    size_t step = len / 4096;
    size_t i, cnt = 0;
    if (!step) step = 1;
    for (i = 0; i < len; i += step) {
        sum += p[i];
        cnt++;
    }
    return cnt ? (unsigned)(sum / cnt) : 0;
}

static int decode_probe(const char *path, unsigned thumb_mode, unsigned width, unsigned height, unsigned max_frames, unsigned probe_flags, unsigned disp_h) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror("open input"); return 20; }
    fseek(f, 0, SEEK_END);
    long flen = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (flen <= 0) { fclose(f); return 21; }
    unsigned char *compressed = malloc((size_t)flen);
    if (!compressed) { fclose(f); return 22; }
    if (fread(compressed, 1, (size_t)flen, f) != (size_t)flen) {
        fclose(f); free(compressed); return 23;
    }
    fclose(f);

    au_list aus = {0};
    if (split_simple_annexb(compressed, (size_t)flen, &aus) != 0) {
        fprintf(stderr, "unsupported or empty Annex-B input\n");
        free(compressed);
        return 24;
    }
    if (max_frames && aus.count > max_frames) {
        aus.count = max_frames;
        printf("annexb: truncating test to %u access-unit(s)\n", max_frames);
    }

    int result = 26;
    OMX_ERRORTYPE err;
    OMX_CALLBACKTYPE cb;
    memset(&cb, 0, sizeof(cb));
    cb.EventHandler = cb_event;
    cb.EmptyBufferDone = cb_empty_done;
    cb.FillBufferDone = cb_fill_done;

    typedef unsigned (*utopia_init_fn)(void);
    typedef int (*mmio_init_fn)(void);
    typedef int (*mpool_init_fn)(void);
    typedef int (*mpool_mapping_fn)(unsigned int miu, unsigned int pa, unsigned int len, unsigned int type);
    typedef void *(*pa2kseg1_fn)(unsigned int pa);
    utopia_init_fn msos_init = (utopia_init_fn)dlsym(RTLD_DEFAULT, "MsOS_Init");
    utopia_init_fn utopia_init = (utopia_init_fn)dlsym(RTLD_DEFAULT, "UtopiaInit");
    mpool_init_fn mpool_init = (mpool_init_fn)dlsym(RTLD_DEFAULT, "MsOS_MPool_Init");
    mpool_mapping_fn mpool_mapping = (mpool_mapping_fn)dlsym(RTLD_DEFAULT, "MsOS_MPool_Mapping");
    pa2kseg1_fn pa2kseg1 = (pa2kseg1_fn)dlsym(RTLD_DEFAULT, "MsOS_PA2KSEG1");
    mmio_init_fn mmio_init = (mmio_init_fn)dlsym(RTLD_DEFAULT, "MDrv_MMIO_Init");
    if (!pa2kseg1) pa2kseg1 = (pa2kseg1_fn)dlsym(RTLD_DEFAULT, "MsOS_MPool_PA2KSEG1");
    if (msos_init) {
        unsigned msrc = msos_init();
        printf("decode MsOS_Init -> 0x%x\n", msrc);
    } else {
        printf("decode MsOS_Init symbol missing\n");
    }
    if (mpool_init) {
        int mirc = mpool_init();
        printf("decode MsOS_MPool_Init -> %d\n", mirc);
    } else {
        printf("decode MsOS_MPool_Init symbol missing\n");
    }
    if (mmio_init) {
        int mmiorc = mmio_init();
        printf("decode MDrv_MMIO_Init -> %d\n", mmiorc);
    } else {
        printf("decode MDrv_MMIO_Init symbol missing\n");
    }
    if (mpool_mapping) {
        int maprc = mpool_mapping(0, 0x08c00000U, 0x01000000U, 1);
        printf("decode map VDEC_STREAMBUFFER -> %d\n", maprc);
        /* The stock detiler resolves both planes via MsOS_MPool_PA2KSEG0. */
        int fbmaprc = mpool_mapping(0, 0x09c00000U, 0x0ac00000U, 0);
        printf("decode map VDEC_FRAMEBUFFER -> %d\n", fbmaprc);
        if (pa2kseg1) {
            void *testva = pa2kseg1(0x08c80000U);
            printf("decode PA2KSEG1(0x08c80000) -> %p\n", testva);
        } else {
            printf("decode PA2KSEG1 symbol missing\n");
        }
    } else {
        printf("decode MsOS_MPool_Mapping symbol missing\n");
    }
    if (utopia_init) {
        unsigned urc = utopia_init();
        printf("decode UtopiaInit -> 0x%x\n", urc);
    } else {
        printf("decode UtopiaInit symbol missing\n");
    }

    err = g.OMX_GetHandle(&g.comp, "OMX.MS.AVC.Decoder", &g, &cb);
    printf("decode OMX_GetHandle -> 0x%x comp=%p\n", (unsigned)err, g.comp);
    if (err != OMX_ErrorNone || !g.comp) return 25;

    OMX_COMPONENTTYPE *c = (OMX_COMPONENTTYPE *)g.comp;
    OMX_INDEXTYPE thumb_index = 0;
    err = c->GetExtensionIndex(g.comp, "OMX.MS.index.ThumbnailMode", &thumb_index);
    printf("decode GetExtensionIndex -> 0x%x index=0x%x\n", (unsigned)err, (unsigned)thumb_index);
    if (err != OMX_ErrorNone || !thumb_index) goto free_handle;
    err = c->SetConfig(g.comp, thumb_index, &thumb_mode);
    printf("decode SetConfig ThumbnailMode=%u -> 0x%x\n", thumb_mode, (unsigned)err);
    if (err != OMX_ErrorNone) goto free_handle;

    OMX_PARAM_PORTDEFINITIONTYPE in, out;
    if (get_portdef(0, &in) == OMX_ErrorNone) {
        in.format.video.nFrameWidth = width;
        in.format.video.nFrameHeight = height;
        in.format.video.eCompressionFormat = OMX_VIDEO_CodingAVC;
        err = c->SetParameter(g.comp, OMX_IndexParamPortDefinition, &in);
        printf("decode SetParameter input %ux%u -> 0x%x\n", width, height, (unsigned)err);
    }
    if (get_portdef(1, &out) == OMX_ErrorNone) {
        out.format.video.nFrameWidth = width;
        out.format.video.nFrameHeight = height;
        out.format.video.eColorFormat = OMX_COLOR_FormatYUV420Planar;
        err = c->SetParameter(g.comp, OMX_IndexParamPortDefinition, &out);
        printf("decode SetParameter output %ux%u -> 0x%x\n", width, height, (unsigned)err);
    }
    get_portdef(0, &in);
    get_portdef(1, &out);
    dump_portdef("decode-input-configured", &in);
    dump_portdef("decode-output-configured", &out);

    err = c->SendCommand(g.comp, OMX_CommandStateSet, OMX_StateIdle, NULL);
    printf("decode command idle -> 0x%x\n", (unsigned)err);
    if (err != OMX_ErrorNone) goto free_handle;

    OMX_BUFFERHEADERTYPE **inbufs = calloc(in.nBufferCountActual, sizeof(*inbufs));
    OMX_BUFFERHEADERTYPE **outbufs = calloc(out.nBufferCountActual, sizeof(*outbufs));
    if (!inbufs || !outbufs) goto free_handle;
    for (OMX_U32 i = 0; i < in.nBufferCountActual; i++) {
        err = c->AllocateBuffer(g.comp, &inbufs[i], 0, &g, in.nBufferSize);
        printf("allocate input[%u] -> 0x%x hdr=%p buf=%p len=%u\n", (unsigned)i, (unsigned)err,
               inbufs[i], inbufs[i] ? inbufs[i]->pBuffer : NULL,
               inbufs[i] ? (unsigned)inbufs[i]->nAllocLen : 0);
        if (err == OMX_ErrorNone) qpush_infree(inbufs[i]);
    }
    for (OMX_U32 i = 0; i < out.nBufferCountActual; i++) {
        err = c->AllocateBuffer(g.comp, &outbufs[i], 1, &g, out.nBufferSize);
        printf("allocate output[%u] -> 0x%x hdr=%p buf=%p len=%u\n", (unsigned)i, (unsigned)err,
               outbufs[i], outbufs[i] ? outbufs[i]->pBuffer : NULL,
               outbufs[i] ? (unsigned)outbufs[i]->nAllocLen : 0);
    }

    int waitrc = wait_state(OMX_StateIdle, 3000);
    printf("decode wait idle -> %d state_done=%u events=%u errors=%u\n",
           waitrc, g.state_done, g.event_count, g.error_count);
    if (waitrc != 0) goto cleanup_transition;

    err = c->SendCommand(g.comp, OMX_CommandStateSet, OMX_StateExecuting, NULL);
    printf("decode command executing -> 0x%x\n", (unsigned)err);
    waitrc = wait_state(OMX_StateExecuting, 3000);
    printf("decode wait executing -> %d state_done=%u errors=%u\n", waitrc, g.state_done, g.error_count);
    if (err != OMX_ErrorNone || waitrc != 0) goto cleanup_transition;

    if (!(probe_flags & 1U)) {
        for (OMX_U32 i = 0; i < out.nBufferCountActual; i++) {
            err = c->FillThisBuffer(g.comp, outbufs[i]);
            printf("initial fill[%u] -> 0x%x\n", (unsigned)i, (unsigned)err);
        }
    } else {
        printf("initial fills skipped by probe flags\n");
    }

    FILE *video = NULL;
    if (probe_flags & 4U) {
        signal(SIGPIPE, SIG_IGN);
        video = fdopen(3, "wb");
        if (!video) {
            perror("I420 output fd 3");
            goto cleanup_transition;
        }
    }
    size_t fed = 0, presented = 0;
    unsigned long long started = monotonic_us(), last = started;
    unsigned long long max_gap = 0, max_write = 0, write_total = 0;
    unsigned peak_pending = 0;
    int output_eos = 0;
    int eos_sent = 0, done = 0;
    unsigned loop_ticks = 0;
    if (probe_flags & 2U) {
        printf("input feeding skipped by probe flags; waiting 500 ms before cleanup\n");
        usleep(500000);
        done = 1;
    }
    while (!done && presented < aus.count + 8 && loop_ticks < 5000) {
        OMX_BUFFERHEADERTYPE *ib = NULL;
        /* Drain output before submitting more input. EmptyBufferDone only
           acknowledges the ES copy, not completion of decoding. */
        if (!eos_sent && fed < presented + 12 && wait_input_free(&ib, 1) == 0) {
            au_t *a = &aus.au[fed];
            if (a->size > ib->nAllocLen) {
                fprintf(stderr, "access unit %u too large: %u > %u\n",
                        (unsigned)fed, (unsigned)a->size, (unsigned)ib->nAllocLen);
                done = 1;
                break;
            }
            /* The ES copy uses pBuffer and nFilledLen verbatim. */
            memcpy(ib->pBuffer, a->data, a->size);
            ib->nOffset = 0;
            ib->nFilledLen = a->size;
            ib->nFlags = OMX_BUFFERFLAG_ENDOFFRAME;
            ib->nTimeStamp = (OMX_TICKS)(fed * 33333ULL);
            if (fed + 1 == aus.count) {
                ib->nFlags |= OMX_BUFFERFLAG_EOS;
                eos_sent = 1;
            }
            printf("feed au=%u bytes=%u flags=0x%x\n", (unsigned)fed,
                   (unsigned)a->size, (unsigned)ib->nFlags);
            err = c->EmptyThisBuffer(g.comp, ib);
            printf("feed-result au=%u -> 0x%x\n", (unsigned)fed, (unsigned)err);
            if (err != OMX_ErrorNone) {
                printf("EmptyThisBuffer au=%u -> 0x%x\n", (unsigned)fed, (unsigned)err);
                qpush_infree(ib);
                done = 1;
                break;
            }
            fed++;
            if (fed > presented + peak_pending) peak_pending = fed - presented;
            if (fed >= aus.count) eos_sent = 1;
            ib = NULL;
        }

        OMX_BUFFERHEADERTYPE *ob = NULL;
        pthread_mutex_lock(&g.lock);
        ob = qpop_fill();
        pthread_mutex_unlock(&g.lock);
        if (ob) {
            if (!ob->pBuffer || ob->nOffset > ob->nAllocLen ||
                ob->nFilledLen > ob->nAllocLen - ob->nOffset) {
                fprintf(stderr, "Invalid OMX output range\n");
                break;
            }
            unsigned char *base = ob->pBuffer + ob->nOffset;
            size_t len = ob->nFilledLen;
            unsigned long long received = monotonic_us();
            if (len) {
                if (!presented)
                    printf("OMX_FIRST t_us=%llu startup_us=%llu\n", received, received - started);
                else if (received - last > max_gap)
                    max_gap = received - last;
                last = received;
            }
            size_t scanlen = len;
            unsigned long long checksum = 1469598103934665603ULL;
            size_t ysz = (size_t)width * height;
            size_t csz = ysz / 4;
            unsigned nonzero = 0;
            for (size_t z = 0; z < scanlen; z += 4096) {
                checksum = (checksum ^ base[z]) * 1099511628211ULL;
                if (base[z]) nonzero++;
            }
            printf("output-frame #%u len=%u scan=%u nonzero-samples=%u meanY=%u meanU=%u meanV=%u checksum=%llx flags=0x%x\n",
                   (unsigned)presented, (unsigned)len, (unsigned)scanlen, nonzero,
                   scanlen >= ysz ? plane_mean(base, ysz) : 0,
                   scanlen >= ysz + csz ? plane_mean(base + ysz, csz) : 0,
                   scanlen >= ysz + 2*csz ? plane_mean(base + ysz + csz, csz) : 0,
                   checksum, (unsigned)ob->nFlags);
            if (video && len) {
                unsigned long long before = monotonic_us();
                int wok = 1;
                /* flag bit 1: decimate to half rate, write only even frames */
                if ((probe_flags & 1U) && (presented & 1U)) wok = -1;
                if (len != ysz + 2 * csz || !thumb_mode) wok = 0;
                if (wok == 1 && disp_h && disp_h < height) {
                    /* Crop macroblock-alignment padding rows. The detiler writes
                       packed planes at the coded height with stride = width. */
                    size_t cw = width / 2, dh = disp_h / 2;
                    wok = fwrite(base, 1, (size_t)width * disp_h, video) == (size_t)width * disp_h &&
                          fwrite(base + ysz, 1, cw * dh, video) == cw * dh &&
                          fwrite(base + ysz + csz, 1, cw * dh, video) == cw * dh;
                } else if (wok == 1) {
                    wok = fwrite(base, 1, len, video) == len;
                }
                if (wok == -1) {
                    /* skipped by decimation */
                } else if (!wok || fflush(video)) {
                    fprintf(stderr, "I420 output failed\n");
                    break;
                }
                unsigned long long elapsed = monotonic_us() - before;
                write_total += elapsed;
                if (elapsed > max_write) max_write = elapsed;
                if (presented % 30 == 0 || elapsed > 50000)
                    printf("OMX_PIPE t_us=%llu index=%u pts_us=%lld fed=%u write_us=%llu\n",
                           received, (unsigned)presented, (long long)ob->nTimeStamp,
                           (unsigned)fed, elapsed);
            } else if (presented < 3 && scanlen) {
                char oname[256];
                snprintf(oname, sizeof(oname), "/home/chiq/pip/omx-frame-%u.i420", (unsigned)presented);
                FILE *of = fopen(oname, "wb");
                if (of) {
                    fwrite(base, 1, scanlen, of);
                    fclose(of);
                }
            }
            if (len) presented++;
            if (!(ob->nFlags & OMX_BUFFERFLAG_EOS)) {
                ob->nOffset = 0;
                ob->nFilledLen = 0;
                ob->nFlags = 0;
                err = c->FillThisBuffer(g.comp, ob);
                if (err != OMX_ErrorNone) printf("requeue fill -> 0x%x\n", (unsigned)err);
            } else {
                output_eos = 1;
                done = 1;
            }
            continue;
        }

        loop_ticks++;
        usleep(2000);
        if (g.error_count) {
            printf("decode aborting after OMX error\n");
            done = 1;
        }
    }
    if (video) fclose(video);
    printf("OMX_STATS frames=%u eos=%d peak_pending=%u max_gap_us=%llu write_total_us=%llu max_write_us=%llu elapsed_us=%llu\n",
           (unsigned)presented, output_eos, peak_pending, max_gap, write_total,
           max_write, monotonic_us() - started);
    pthread_mutex_lock(&g.lock);
    if (!g.error_count && ((probe_flags & 2U) ||
        (output_eos && fed == aus.count && presented == aus.count))) result = 0;
    if (loop_ticks >= 5000) printf("decode timed out in polling loop\n");
    printf("decode summary: fed=%u/%u empty=%u fill=%u errors=%u settings=%u\n",
           (unsigned)fed, (unsigned)aus.count, g.empty_count, g.fill_count,
           g.error_count, g.settings_changed);
    pthread_mutex_unlock(&g.lock);

cleanup_transition:
    err = c->SendCommand(g.comp, OMX_CommandStateSet, OMX_StateIdle, NULL);
    printf("cleanup command idle -> 0x%x wait=%d\n", (unsigned)err, wait_state(OMX_StateIdle, 1500));
    err = c->SendCommand(g.comp, OMX_CommandStateSet, OMX_StateLoaded, NULL);
    printf("cleanup command loaded -> 0x%x\n", (unsigned)err);
    for (OMX_U32 i = 0; i < in.nBufferCountActual; i++) {
        if (inbufs[i]) c->FreeBuffer(g.comp, 0, inbufs[i]);
    }
    for (OMX_U32 i = 0; i < out.nBufferCountActual; i++) {
        if (outbufs[i]) c->FreeBuffer(g.comp, 1, outbufs[i]);
    }
    printf("cleanup wait loaded -> %d\n", wait_state(OMX_StateLoaded, 1500));
    free(inbufs);
    free(outbufs);

free_handle:
    err = g.OMX_FreeHandle(g.comp);
    printf("decode OMX_FreeHandle -> 0x%x\n", (unsigned)err);
    free(aus.au);
    free(compressed);
    return err == OMX_ErrorNone ? result : 27;
}

int main(int argc, char **argv) {
    if (argc > 7 && (parse_u32_dec(argv[7]) & 4U) && fcntl(3, F_GETFL) < 0) {
        fprintf(stderr, "Flag 4 requires fd 3 for raw I420 output\n");
        return 64;
    }
    int level = 0;
    if (argc > 1) {
        const char *a = argv[1];
        while (*a >= '0' && *a <= '9') level = level * 10 + (*a++ - '0');
    }
    OMX_ERRORTYPE err;
    OMX_CALLBACKTYPE cb;

    setbuf(stdout, NULL);
    setbuf(stderr, NULL);
    printf("omxprobe level=%d\n", level);
    if (load_omx() != 0)
        return 2;

    err = g.OMX_Init();
    printf("OMX_Init -> 0x%x\n", (unsigned)err);
    if (err != OMX_ErrorNone)
        return 3;

    for (OMX_U32 i = 0; i < 64; i++) {
        char name[128] = {0};
        err = g.OMX_ComponentNameEnum(name, sizeof(name), i);
        if (err != OMX_ErrorNone)
            break;
        printf("component[%u]=%s\n", (unsigned)i, name);
    }

    if (level >= 2) {
        if (argc < 3) {
            fprintf(stderr, "usage: omxprobe 2 <annexb.264> [thumbnail-mode] [width height] [max-frames] [flags]\n");
            return 64;
        }
        unsigned mode = (argc > 3) ? (unsigned)parse_u32_dec(argv[3]) : 2;
        unsigned width = (argc > 4) ? (unsigned)parse_u32_dec(argv[4]) : 1280;
        unsigned height = (argc > 5) ? (unsigned)parse_u32_dec(argv[5]) : 720;
        unsigned max_frames = (argc > 6) ? parse_u32_dec(argv[6]) : 0;
        unsigned probe_flags = (argc > 7) ? parse_u32_dec(argv[7]) : 0;
        unsigned disp_h = (argc > 8) ? parse_u32_dec(argv[8]) : 0;
        int drc = decode_probe(argv[2], mode, width, height, max_frames, probe_flags, disp_h);
        err = g.OMX_Deinit();
        printf("OMX_Deinit -> 0x%x\n", (unsigned)err);
        return drc;
    }

    memset(&cb, 0, sizeof(cb));
    cb.EventHandler = cb_event;
    cb.EmptyBufferDone = cb_empty_done;
    cb.FillBufferDone = cb_fill_done;

    err = g.OMX_GetHandle(&g.comp, "OMX.MS.AVC.Decoder", &g, &cb);
    printf("OMX_GetHandle OMX.MS.AVC.Decoder -> 0x%x comp=%p\n",
           (unsigned)err, g.comp);
    if (err != OMX_ErrorNone || !g.comp)
        goto deinit;

    printf("component header: size=%u version=0x%x private=%p app=%p\n",
           (unsigned)((OMX_COMPONENTTYPE *)g.comp)->nSize, (unsigned)((OMX_COMPONENTTYPE *)g.comp)->nVersion.nVersion,
           ((OMX_COMPONENTTYPE *)g.comp)->pComponentPrivate, ((OMX_COMPONENTTYPE *)g.comp)->pApplicationPrivate);

    OMX_INDEXTYPE thumb_index = (OMX_INDEXTYPE)0;
    err = ((OMX_COMPONENTTYPE *)g.comp)->GetExtensionIndex(g.comp, "OMX.MS.index.ThumbnailMode", &thumb_index);
    printf("GetExtensionIndex ThumbnailMode -> 0x%x index=0x%x\n",
           (unsigned)err, (unsigned)thumb_index);

    OMX_PARAM_PORTDEFINITIONTYPE in, out;
    err = get_portdef(0, &in);
    printf("GetParameter input -> 0x%x\n", (unsigned)err);
    if (err == OMX_ErrorNone) dump_portdef("input-before", &in);
    err = get_portdef(1, &out);
    printf("GetParameter output -> 0x%x\n", (unsigned)err);
    if (err == OMX_ErrorNone) dump_portdef("output-before", &out);

    if (level >= 1 && thumb_index) {
        OMX_U32 enable = (argc > 2) ? (OMX_U32)parse_u32_dec(argv[2]) : 1;
        err = ((OMX_COMPONENTTYPE *)g.comp)->SetConfig(g.comp, thumb_index, &enable);
        printf("SetConfig ThumbnailMode=%u -> 0x%x\n", (unsigned)enable, (unsigned)err);
        err = get_portdef(1, &out);
        printf("GetParameter output-after-thumb -> 0x%x\n", (unsigned)err);
        if (err == OMX_ErrorNone) dump_portdef("output-after-thumb", &out);
    }

    err = g.OMX_FreeHandle(g.comp);
    printf("OMX_FreeHandle -> 0x%x\n", (unsigned)err);

deinit:
    err = g.OMX_Deinit();
    printf("OMX_Deinit -> 0x%x\n", (unsigned)err);
    return 0;
}
