#include "omx_mock.h"

#include <stdio.h>
#include <string.h>

struct counters {
    unsigned empty_done;
    unsigned fill_done;
};

static void empty_done(void *opaque, struct omx_mock_buffer *buffer) {
    struct counters *counts = opaque;
    (void)buffer;
    counts->empty_done++;
}

static void fill_done(void *opaque, struct omx_mock_buffer *buffer) {
    struct counters *counts = opaque;
    (void)buffer;
    counts->fill_done++;
}

static int self_test(void) {
    struct counters counts = {0, 0};
    struct omx_mock_buffer input = {0};
    struct omx_mock_buffer output = {0};
    struct omx_mock_component component;
    const struct omx_mock_callbacks callbacks = {
        .empty_buffer_done = empty_done,
        .fill_buffer_done = fill_done,
        .opaque = &counts,
    };

    omx_mock_init(&component, callbacks);
    if (omx_mock_bind_buffers(&component, &input, &output) ||
        omx_mock_set_state(&component, OMX_MOCK_IDLE) ||
        omx_mock_set_state(&component, OMX_MOCK_EXECUTING) ||
        omx_mock_empty_this_buffer(&component, 123) ||
        omx_mock_fill_this_buffer(&component) ||
        omx_mock_step(&component) || counts.empty_done != 1 ||
        counts.fill_done != 1 || output.filled != 123 ||
        omx_mock_set_state(&component, OMX_MOCK_IDLE) ||
        omx_mock_set_state(&component, OMX_MOCK_LOADED) ||
        omx_mock_shutdown(&component)) {
        fputs("offline OMX lifecycle mock failed\n", stderr);
        return 1;
    }
    puts("offline OMX lifecycle mock passed");
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--self-test") == 0)
        return self_test();
    fputs("target OMX execution is disabled: VDEC resource isolation is not demonstrated\n", stderr);
    return 2;
}
