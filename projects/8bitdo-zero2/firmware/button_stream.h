#ifndef ZERO2_BUTTON_STREAM_H
#define ZERO2_BUTTON_STREAM_H

#include <stdint.h>

#define Z2_QUEUE_CAPACITY 16u
#define Z2_PACKET_SIZE 8u
#define Z2_PROTOCOL_VERSION 3u
#define Z2_FLAG_OVERFLOW 1u
#define Z2_FLAG_BASELINE 2u

struct z2_stream {
    uint32_t queue[Z2_QUEUE_CAPACITY];
    uint32_t observed, epoch;
    uint16_t connection;
    uint8_t head, count, sequence, flags, ready;
};

typedef int (*z2_send_fn)(void *context, uint16_t connection,
                          const uint8_t *packet, uint16_t length);

void z2_stream_init(struct z2_stream *stream);
int z2_stream_poll(struct z2_stream *stream, int connected, uint16_t connection,
                   uint32_t epoch, int subscribed, uint32_t keys,
                   z2_send_fn send, void *context);
#endif
