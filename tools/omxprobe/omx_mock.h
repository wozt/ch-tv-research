#ifndef CHIQ_OMX_MOCK_H
#define CHIQ_OMX_MOCK_H

#include <stdbool.h>
#include <stddef.h>

enum omx_mock_state {
    OMX_MOCK_LOADED,
    OMX_MOCK_IDLE,
    OMX_MOCK_EXECUTING,
};

enum omx_mock_status {
    OMX_MOCK_OK = 0,
    OMX_MOCK_BAD_STATE = -1,
    OMX_MOCK_BAD_ARGUMENT = -2,
    OMX_MOCK_BUSY = -3,
};

enum omx_mock_owner {
    OMX_MOCK_CLIENT,
    OMX_MOCK_COMPONENT,
};

struct omx_mock_buffer {
    enum omx_mock_owner owner;
    bool queued;
    size_t filled;
};

struct omx_mock_callbacks {
    void (*empty_buffer_done)(void *opaque, struct omx_mock_buffer *buffer);
    void (*fill_buffer_done)(void *opaque, struct omx_mock_buffer *buffer);
    void *opaque;
};

struct omx_mock_component {
    enum omx_mock_state state;
    struct omx_mock_buffer *input;
    struct omx_mock_buffer *output;
    struct omx_mock_callbacks callbacks;
};

void omx_mock_init(struct omx_mock_component *component,
                   struct omx_mock_callbacks callbacks);
int omx_mock_bind_buffers(struct omx_mock_component *component,
                          struct omx_mock_buffer *input,
                          struct omx_mock_buffer *output);
int omx_mock_set_state(struct omx_mock_component *component,
                       enum omx_mock_state next);
int omx_mock_empty_this_buffer(struct omx_mock_component *component,
                               size_t filled);
int omx_mock_fill_this_buffer(struct omx_mock_component *component);
int omx_mock_step(struct omx_mock_component *component);
int omx_mock_shutdown(struct omx_mock_component *component);

#endif
