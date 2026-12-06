#include "pip.h"

#include <stdlib.h>
#include <string.h>

int pip_frame_queue_init(struct pip_frame_queue *queue, size_t capacity)
{
    if (!queue || !capacity)
        return PIP_ERR_ARGUMENT;
    memset(queue, 0, sizeof(*queue));
    queue->entries = calloc(capacity, sizeof(*queue->entries));
    if (!queue->entries)
        return PIP_ERR_IO;
    queue->capacity = capacity;
    return PIP_OK;
}

int pip_frame_queue_push(struct pip_frame_queue *queue, const struct pip_frame *frame)
{
    size_t slot;

    if (!queue || !frame || !frame->data || !frame->bytes || queue->count == queue->capacity)
        return PIP_ERR_STATE;
    slot = (queue->head + queue->count) % queue->capacity;
    queue->entries[slot] = *frame;
    queue->count++;
    return PIP_OK;
}

int pip_frame_queue_pop(struct pip_frame_queue *queue, struct pip_frame *frame)
{
    if (!queue || !frame || !queue->count)
        return PIP_ERR_STATE;
    *frame = queue->entries[queue->head];
    memset(&queue->entries[queue->head], 0, sizeof(queue->entries[queue->head]));
    queue->head = (queue->head + 1) % queue->capacity;
    queue->count--;
    return PIP_OK;
}

void pip_frame_release(struct pip_frame *frame)
{
    if (!frame)
        return;
    if (frame->release)
        frame->release(frame->release_opaque, frame->data);
    memset(frame, 0, sizeof(*frame));
}

void pip_frame_queue_destroy(struct pip_frame_queue *queue)
{
    struct pip_frame frame;

    if (!queue)
        return;
    while (pip_frame_queue_pop(queue, &frame) == PIP_OK)
        pip_frame_release(&frame);
    free(queue->entries);
    memset(queue, 0, sizeof(*queue));
}

struct self_test_owner {
    unsigned release_count;
};

static void release_owned_frame(void *opaque, uint8_t *data)
{
    struct self_test_owner *owner = opaque;

    owner->release_count++;
    free(data);
}

int pip_frame_queue_self_test(void)
{
    struct pip_frame_queue queue;
    struct pip_frame first;
    struct pip_frame second;
    struct pip_frame output;
    struct self_test_owner owner = {0};
    uint8_t *data = malloc(4);
    uint8_t *data2 = malloc(4);
    int result;

    memset(&queue, 0, sizeof(queue));
    memset(&output, 0, sizeof(output));

    if (!data || !data2) {
        free(data);
        free(data2);
        return PIP_ERR_IO;
    }
    memset(data, 0xa5, 4);
    memset(data2, 0x5a, 4);
    memset(&first, 0, sizeof(first));
    first.data = data;
    first.bytes = 4;
    first.release = release_owned_frame;
    first.release_opaque = &owner;
    second = first;
    second.data = data2;
    result = pip_frame_queue_init(&queue, 1);
    if (!result)
        result = pip_frame_queue_push(&queue, &first);
    if (!result && pip_frame_queue_push(&queue, &second) != PIP_ERR_STATE)
        result = PIP_ERR_STATE;
    if (!result)
        result = pip_frame_queue_pop(&queue, &output);
    if (!result && (output.data != data || output.bytes != 4 ||
                    output.release != release_owned_frame))
        result = PIP_ERR_STATE;
    /* A popped frame remains owned by the caller, including on an assertion failure. */
    if (output.data)
        pip_frame_release(&output);
    pip_frame_queue_destroy(&queue);
    pip_frame_release(&second);
    if (owner.release_count != 2)
        result = PIP_ERR_STATE;
    return result;
}
