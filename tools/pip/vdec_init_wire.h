/*
 * Passive wire-layout check for the target legacy VDEC EX initialisation
 * record.  This header deliberately has no VDEC, CMA, MPool, or device API.
 *
 * Evidence: the stock libOMX.MStar.so copies exactly 0x8d bytes to a local
 * argument immediately before MApi_VDEC_EX_Init.  The semantic field order
 * matches the M7322 legacy VDEC_EX_InitParam declarations in the public T31
 * reference header.  The SDK's packing macro is build-dependent, so this
 * explicitly packed type describes the recovered target wire format rather
 * than relying on the host compiler's interpretation of that SDK header.
 *
 * This is not permission to populate addresses or call the target API.  All
 * address-bearing fields remain an ownership and cache-contract gate.
 */
#ifndef CHIQ_PIP_VDEC_INIT_WIRE_H
#define CHIQ_PIP_VDEC_INIT_WIRE_H

#include <stddef.h>
#include <stdint.h>

struct pip_vdec_ex_sys_config_wire {
    uint32_t firmware_addr;
    uint32_t firmware_size;
    uint32_t code_addr;
    uint32_t code_size;
    uint32_t frame_addr;
    uint32_t frame_size;
    uint32_t bitstream_addr;
    uint32_t bitstream_size;
    uint32_t driver_process_addr;
    uint32_t driver_process_size;
    uint32_t vlc_table_addr;
    uint32_t vlc_table_size;
    uint32_t debug_level;
    uint32_t firmware_source;
} __attribute__((packed));

struct pip_vdec_ex_video_info_wire {
    uint32_t source_mode;
    uint32_t timestamp_type;
    uint32_t mjpeg_scale_factor;
    uint8_t without_nal_start_code;
    uint32_t frame_rate;
    uint32_t frame_rate_base;
    uint16_t width[8];
    uint16_t height[8];
    uint16_t number_of_sizes;
} __attribute__((packed));

struct pip_vdec_ex_frame_reduction_wire {
    uint32_t horizontal_mode;
    uint32_t vertical_mode;
    uint8_t enabled;
} __attribute__((packed));

struct pip_vdec_ex_init_wire {
    uint32_t version;
    uint32_t codec_type;
    struct pip_vdec_ex_sys_config_wire sys_config;
    struct pip_vdec_ex_video_info_wire video_info;
    uint8_t dynamic_scaling_enabled;
    uint8_t disable_drop_error_frame;
    uint8_t disable_error_concealment;
    uint8_t repeat_last_field;
    uint8_t error_threshold;
    uint32_t dynamic_scaling_width;
    uint32_t dynamic_scaling_height;
    struct pip_vdec_ex_frame_reduction_wire frame_reduction;
} __attribute__((packed));

_Static_assert(sizeof(struct pip_vdec_ex_sys_config_wire) == 0x38,
               "VDEC sys-config wire size changed");
_Static_assert(sizeof(struct pip_vdec_ex_video_info_wire) == 0x37,
               "VDEC video-info wire size changed");
_Static_assert(sizeof(struct pip_vdec_ex_frame_reduction_wire) == 0x09,
               "VDEC frame-reduction wire size changed");
_Static_assert(sizeof(struct pip_vdec_ex_init_wire) == 0x8d,
               "target VDEC init wire size changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, sys_config) == 0x08,
               "VDEC sys-config wire offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, video_info) == 0x40,
               "VDEC video-info wire offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, dynamic_scaling_enabled) == 0x77,
               "VDEC dynamic-scaling flag offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, error_threshold) == 0x7b,
               "VDEC error-threshold offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, dynamic_scaling_width) == 0x7c,
               "VDEC dynamic-scaling width offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, dynamic_scaling_height) == 0x80,
               "VDEC dynamic-scaling height offset changed");
_Static_assert(offsetof(struct pip_vdec_ex_init_wire, frame_reduction) == 0x84,
               "VDEC frame-reduction offset changed");

int pip_vdec_init_wire_self_test(void);

#endif
