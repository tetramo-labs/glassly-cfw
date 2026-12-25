#ifndef ANANKE_BUTTON_STREAM_H
#define ANANKE_BUTTON_STREAM_H

typedef unsigned char ag_u8;
typedef unsigned short ag_u16;
typedef unsigned int ag_u32;
#define AG_QUEUE_CAPACITY 16u
#define AG_PACKET_SIZE 8u
#define AG_FLAG_OVERFLOW 1u
#define AG_FLAG_BASELINE 2u

struct ag_stream {
    ag_u32 queue[AG_QUEUE_CAPACITY];
    ag_u32 observed;
    ag_u32 epoch;
    ag_u16 connection;
    ag_u8 head, count, sequence, flags, ready;
};

typedef int (*ag_send_fn)(void *context, ag_u16 connection, const ag_u8 *packet, ag_u16 length);

void ag_stream_init(struct ag_stream *stream);
int ag_stream_poll(struct ag_stream *stream, ag_u16 connection, ag_u32 epoch,
                   int subscribed, ag_u32 keys, ag_send_fn send, void *context);

#endif
