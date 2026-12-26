/*
 * Independent PIP application interfaces for CHiQ U43H7L.
 *
 * This code deliberately contains no CMA, VDEC, MIOMAP, XC, or TVOS-service
 * calls.  A VDEC backend can only be enabled after its independently-owned
 * allocation, cache, acquire, and release contract has been demonstrated.
 */
#ifndef CHIQ_PIP_H
#define CHIQ_PIP_H

#include <stddef.h>
#include <stdint.h>
#include <signal.h>

enum pip_status {
    PIP_OK = 0,
    PIP_ERR_ARGUMENT = 2,
    PIP_ERR_IO = 3,
    PIP_ERR_FORMAT = 4,
    PIP_ERR_STATE = 5,
    PIP_ERR_UNAVAILABLE = 77,
};

enum pip_yuv_matrix {
    PIP_YUV_BT601 = 0,
    PIP_YUV_BT709 = 1,
};

enum pip_yuv_range {
    PIP_YUV_FULL_RANGE = 0,
    PIP_YUV_LIMITED_RANGE = 1,
};

struct pip_config {
    const char *input_path;
    int x;
    int y;
    int width;
    int height;
    unsigned duration_seconds;
    int loop;
    int inspect_only;
    int overlay_test;
    int gpu_test;
    int self_test;
    const char *raw_i420_path;
    unsigned source_width;
    unsigned source_height;
    unsigned target_fps;
    int gpu_finish;
    unsigned opacity;
    enum pip_yuv_matrix yuv_matrix;
    enum pip_yuv_range yuv_range;
};

struct pip_h264_info {
    uint32_t nal_units;
    uint32_t vcl_units;
    uint32_t idr_units;
    uint32_t sps_units;
    uint32_t pps_units;
    size_t bytes;
};

/* Incremental Annex-B state; no complete elementary stream is retained. */
struct pip_h264_parser {
    struct pip_h264_info info;
    unsigned zero_bytes;
    int expecting_nal_header;
    int saw_start_code;
};

typedef void (*pip_frame_release_fn)(void *opaque, uint8_t *data);

/* A CPU-owned staging frame. It intentionally has no physical address. */
struct pip_frame {
    uint8_t *data;
    size_t bytes;
    unsigned width;
    unsigned height;
    unsigned pitch;
    uint64_t sequence;
    pip_frame_release_fn release;
    void *release_opaque;
};

struct pip_frame_queue {
    struct pip_frame *entries;
    size_t capacity;
    size_t head;
    size_t count;
};

struct pip_renderer {
    void *directfb;
    void *layer;
    void *window;
    void *surface;
    void *egl_display;
    void *egl_surface;
    void *egl_context;
    unsigned gl_program;
    unsigned gl_texture_y[2];
    unsigned gl_texture_u[2];
    unsigned gl_texture_v[2];
    unsigned texture_set;
    unsigned texture_sets_valid;
    int uniform_y;
    int uniform_u;
    int uniform_v;
    int uniform_y_offset;
    int uniform_y_scale;
    int uniform_c_scale;
    int uniform_r_cr;
    int uniform_g_cb;
    int uniform_g_cr;
    int uniform_b_cb;
    unsigned texture_width;
    unsigned texture_height;
    enum pip_yuv_matrix cached_matrix;
    enum pip_yuv_range cached_range;
    int colour_valid;
    uint8_t *pack_y;
    uint8_t *pack_u;
    uint8_t *pack_v;
    size_t pack_y_bytes;
    size_t pack_u_bytes;
    size_t pack_v_bytes;
    int finish_each_frame;
    struct {
        double upload_seconds;
        double render_seconds;
        double swap_seconds;
        size_t staging_bytes;
    } last_stats;
    int width;
    int height;
};

/* I420 is three application-owned CPU planes. No physical addresses exist. */
struct pip_i420_frame {
    const uint8_t *y;
    const uint8_t *u;
    const uint8_t *v;
    unsigned width;
    unsigned height;
    unsigned y_pitch;
    unsigned chroma_pitch;
    enum pip_yuv_matrix matrix;
    enum pip_yuv_range range;
};

extern volatile sig_atomic_t pip_stop_requested;

void pip_config_defaults(struct pip_config *config);
int pip_config_parse(struct pip_config *config, int argc, char **argv);
void pip_print_usage(const char *argv0);

int pip_h264_inspect_file(const char *path, struct pip_h264_info *info);
void pip_h264_parser_init(struct pip_h264_parser *parser);
int pip_h264_parser_feed(struct pip_h264_parser *parser, const uint8_t *data,
                         size_t bytes);
int pip_h264_parser_finish(const struct pip_h264_parser *parser,
                           struct pip_h264_info *info);
int pip_h264_self_test(void);

int pip_frame_queue_init(struct pip_frame_queue *queue, size_t capacity);
int pip_frame_queue_push(struct pip_frame_queue *queue,
                         const struct pip_frame *frame);
int pip_frame_queue_pop(struct pip_frame_queue *queue, struct pip_frame *frame);
void pip_frame_release(struct pip_frame *frame);
void pip_frame_queue_destroy(struct pip_frame_queue *queue);
int pip_frame_queue_self_test(void);

/* This is deliberately fail-closed until the standalone VDEC contract exists. */
int pip_vdec_start(const struct pip_config *config, const struct pip_h264_info *info);
void pip_vdec_stop(void);

/* Offline-only assertion of the recovered 0x8d VDEC init wire layout. */
int pip_vdec_init_wire_self_test(void);

int pip_renderer_open(struct pip_renderer *renderer, const struct pip_config *config);
int pip_renderer_draw_wait(struct pip_renderer *renderer, unsigned seconds);
int pip_renderer_egl_open(struct pip_renderer *renderer);
int pip_renderer_draw_i420(struct pip_renderer *renderer,
                           const struct pip_i420_frame *frame);
void pip_renderer_egl_close(struct pip_renderer *renderer);
int pip_renderer_egl_offline_self_test(void);
void pip_renderer_close(struct pip_renderer *renderer);

/* GPU-only test source; it creates no VDEC, CMA, or physical-memory state. */
int pip_gpu_test_run(const struct pip_config *config);
int pip_gpu_test_self_test(void);

void pip_yuv_to_rgb(uint8_t y, uint8_t u, uint8_t v, uint8_t rgb[3]);
void pip_yuv_to_rgb_ex(uint8_t y, uint8_t u, uint8_t v,
                       enum pip_yuv_matrix matrix, enum pip_yuv_range range,
                       uint8_t rgb[3]);
int pip_yuv_rgb_self_test(void);

/*
 * Convert a CPU-owned, linear YUYV422 image to a CPU-owned, tightly packed
 * I420 image.  This is an offline staging primitive only: it accepts no
 * physical address, MPool mapping, or decoder-owned frame.
 */
int pip_yuyv422_to_i420(const uint8_t *source, size_t source_bytes,
                        unsigned width, unsigned height, unsigned source_pitch,
                        uint8_t *destination, size_t destination_bytes);
/*
 * Detile CPU-owned 16x32 YUV420 tiles to tightly packed I420. The tile pitch
 * and width must be multiples of 16. This routine performs no VDEC mapping,
 * cache operation, or decoder-frame release.
 */
int pip_detile_yuv420_16x32_to_i420(const uint8_t *source_luma,
                                    size_t source_luma_bytes,
                                    const uint8_t *source_chroma,
                                    size_t source_chroma_bytes,
                                    unsigned width, unsigned height,
                                    unsigned tile_pitch,
                                    uint8_t *destination,
                                    size_t destination_bytes);
/*
 * As above, but storage and visible geometry are separate.  This supports a
 * crop such as a 854x480 image in an 864-pixel tiled surface.  All geometry
 * is CPU-only and must describe application-owned, coherently mapped ranges.
 */
int pip_detile_yuv420_16x32_crop_to_i420(const uint8_t *source_luma,
                                         size_t source_luma_bytes,
                                         const uint8_t *source_chroma,
                                         size_t source_chroma_bytes,
                                         unsigned storage_width,
                                         unsigned storage_height,
                                         unsigned tile_pitch,
                                         unsigned crop_x, unsigned crop_y,
                                         unsigned visible_width,
                                         unsigned visible_height,
                                         uint8_t *destination,
                                         size_t destination_bytes);
int pip_vdec_output_self_test(void);

void pip_log(const char *level, const char *message);
void pip_logf(const char *level, const char *format, ...);

#endif
