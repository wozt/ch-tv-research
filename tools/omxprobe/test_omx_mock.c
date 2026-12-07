#include "omx_mock.h"

#include <assert.h>
#include <stdio.h>

static unsigned empty_count;
static unsigned fill_count;

static void on_empty(void *opaque, struct omx_mock_buffer *buffer) {
    (void)opaque;
    assert(buffer->owner == OMX_MOCK_CLIENT);
    assert(!buffer->queued);
    empty_count++;
}

static void on_fill(void *opaque, struct omx_mock_buffer *buffer) {
    (void)opaque;
    assert(buffer->owner == OMX_MOCK_CLIENT);
    assert(!buffer->queued);
    fill_count++;
}

int main(void) {
    struct omx_mock_component component;
    struct omx_mock_buffer input = {0};
    struct omx_mock_buffer output = {0};
    const struct omx_mock_callbacks callbacks = {on_empty, on_fill, NULL};

    omx_mock_init(&component, callbacks);
    assert(omx_mock_set_state(&component, OMX_MOCK_EXECUTING) == OMX_MOCK_BAD_STATE);
    assert(omx_mock_bind_buffers(&component, &input, &output) == OMX_MOCK_OK);
    assert(omx_mock_set_state(&component, OMX_MOCK_IDLE) == OMX_MOCK_OK);
    assert(omx_mock_set_state(&component, OMX_MOCK_EXECUTING) == OMX_MOCK_OK);
    assert(omx_mock_empty_this_buffer(&component, 64) == OMX_MOCK_OK);
    assert(omx_mock_empty_this_buffer(&component, 64) == OMX_MOCK_BUSY);
    assert(omx_mock_fill_this_buffer(&component) == OMX_MOCK_OK);
    assert(omx_mock_set_state(&component, OMX_MOCK_IDLE) == OMX_MOCK_BUSY);
    assert(omx_mock_step(&component) == OMX_MOCK_OK);
    assert(empty_count == 1 && fill_count == 1 && output.filled == 64);
    assert(omx_mock_set_state(&component, OMX_MOCK_IDLE) == OMX_MOCK_OK);
    assert(omx_mock_set_state(&component, OMX_MOCK_LOADED) == OMX_MOCK_OK);
    assert(omx_mock_shutdown(&component) == OMX_MOCK_OK);
    puts("omx mock ownership tests passed");
    return 0;
}
