#include "omx_mock.h"

#include <string.h>

void omx_mock_init(struct omx_mock_component *component,
                   struct omx_mock_callbacks callbacks) {
    memset(component, 0, sizeof(*component));
    component->state = OMX_MOCK_LOADED;
    component->callbacks = callbacks;
}

int omx_mock_bind_buffers(struct omx_mock_component *component,
                          struct omx_mock_buffer *input,
                          struct omx_mock_buffer *output) {
    if (!component || !input || !output || component->state != OMX_MOCK_LOADED)
        return OMX_MOCK_BAD_STATE;
    if (input->queued || output->queued)
        return OMX_MOCK_BUSY;
    input->owner = OMX_MOCK_CLIENT;
    output->owner = OMX_MOCK_CLIENT;
    component->input = input;
    component->output = output;
    return OMX_MOCK_OK;
}

int omx_mock_set_state(struct omx_mock_component *component,
                       enum omx_mock_state next) {
    if (!component)
        return OMX_MOCK_BAD_ARGUMENT;
    if (component->state == next)
        return OMX_MOCK_BAD_STATE;
    if (component->state == OMX_MOCK_LOADED && next == OMX_MOCK_IDLE) {
        if (!component->input || !component->output)
            return OMX_MOCK_BAD_STATE;
    } else if (component->state == OMX_MOCK_IDLE && next == OMX_MOCK_EXECUTING) {
        /* Ports are bound; buffers are supplied asynchronously by the client. */
    } else if (component->state == OMX_MOCK_EXECUTING && next == OMX_MOCK_IDLE) {
        if (component->input->queued || component->output->queued)
            return OMX_MOCK_BUSY;
    } else if (component->state == OMX_MOCK_IDLE && next == OMX_MOCK_LOADED) {
        if (component->input->queued || component->output->queued)
            return OMX_MOCK_BUSY;
    } else {
        return OMX_MOCK_BAD_STATE;
    }
    component->state = next;
    return OMX_MOCK_OK;
}

int omx_mock_empty_this_buffer(struct omx_mock_component *component,
                               size_t filled) {
    if (!component || component->state != OMX_MOCK_EXECUTING || !component->input)
        return OMX_MOCK_BAD_STATE;
    if (component->input->owner != OMX_MOCK_CLIENT || component->input->queued)
        return OMX_MOCK_BUSY;
    component->input->filled = filled;
    component->input->owner = OMX_MOCK_COMPONENT;
    component->input->queued = true;
    return OMX_MOCK_OK;
}

int omx_mock_fill_this_buffer(struct omx_mock_component *component) {
    if (!component || component->state != OMX_MOCK_EXECUTING || !component->output)
        return OMX_MOCK_BAD_STATE;
    if (component->output->owner != OMX_MOCK_CLIENT || component->output->queued)
        return OMX_MOCK_BUSY;
    component->output->filled = 0;
    component->output->owner = OMX_MOCK_COMPONENT;
    component->output->queued = true;
    return OMX_MOCK_OK;
}

int omx_mock_step(struct omx_mock_component *component) {
    struct omx_mock_buffer *input;
    struct omx_mock_buffer *output;

    if (!component || component->state != OMX_MOCK_EXECUTING)
        return OMX_MOCK_BAD_STATE;
    input = component->input;
    output = component->output;
    if (!input || !output || !input->queued || !output->queued)
        return OMX_MOCK_BUSY;

    /* A synthetic decoded frame: its bytes remain client-owned in this model. */
    output->filled = input->filled ? input->filled : 1;
    input->filled = 0;
    input->queued = false;
    output->queued = false;
    input->owner = OMX_MOCK_CLIENT;
    output->owner = OMX_MOCK_CLIENT;
    if (component->callbacks.empty_buffer_done)
        component->callbacks.empty_buffer_done(component->callbacks.opaque, input);
    if (component->callbacks.fill_buffer_done)
        component->callbacks.fill_buffer_done(component->callbacks.opaque, output);
    return OMX_MOCK_OK;
}

int omx_mock_shutdown(struct omx_mock_component *component) {
    if (!component || component->state != OMX_MOCK_LOADED)
        return OMX_MOCK_BAD_STATE;
    if ((component->input && component->input->queued) ||
        (component->output && component->output->queued))
        return OMX_MOCK_BUSY;
    component->input = NULL;
    component->output = NULL;
    return OMX_MOCK_OK;
}
