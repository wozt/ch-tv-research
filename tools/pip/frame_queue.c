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

static void free_owned_frame(void *opaque, uint8_t *data)
{
    (void)opaque;
    free(data);
}

int pip_frame_queue_self_test(void)
{
    struct pip_frame_queue queue;
    struct pip_frame input;
    struct pip_frame output;
    uint8_t *data = malloc(4);
    int result;

    if (!data)
        return PIP_ERR_IO;
    memset(data, 0xa5, 4);
    memset(&input, 0, sizeof(input));
    input.data = data;
    input.bytes = 4;
    input.release = free_owned_frame;
    result = pip_frame_queue_init(&queue, 1);
    if (!result)
        result = pip_frame_queue_push(&queue, &input);
    if (!result)
        result = pip_frame_queue_pop(&queue, &output);
    if (!result && output.data != data)
        result = PIP_ERR_STATE;
    if (!result)
        pip_frame_release(&output);
    else
        free(data);
    pip_frame_queue_destroy(&queue);
    return result;
}
