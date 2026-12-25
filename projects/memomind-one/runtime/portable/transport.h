#ifndef MM_TRANSPORT_H
#define MM_TRANSPORT_H
#include <stdint.h>
#include <stddef.h>
#define MM_MESSAGE_LEFT 1u
#define MM_MESSAGE_RIGHT 2u
#define MM_MESSAGE_BOTH 3u
#define MM_MESSAGE_ACK 1u
#define MM_MESSAGE_NACK 3u
#define MM_MESSAGE_REPLY 5u
#define MM_MESSAGE_COMPRESSED 4u
#define MM_MESSAGE_RESET_CONTEXT 8u
#define MM_MESSAGE_MAX 65535u
#define MM_MESSAGE_RESET 0x80u
#define MM_MESSAGE_END 0x40u
#define MM_ACK_HISTORY 3u
#define MM_ACK_ENTRY_SIZE 7u
#define MM_ACK_SIZE 9u
#define MM_ACK_MAX_SIZE 30u
#define MM_REPLY_HDR_SIZE 5u
#define MM_REPLY_MAX_SIZE 255u
#define MM_NACK_FLAGS 1u
#define MM_NACK_CONTEXT 2u
#define MM_NACK_INFLATE 3u
#define MM_NACK_CRC 4u
#define MM_NACK_HANDLER 5u
#define MM_NACK_LIMIT 6u
typedef struct {
    uint8_t *buffer;
    void *inflater;
    uint16_t size, used, message_id, checksum;
    uint8_t length_bytes, active, next_sequence, stream_id, options;
    uint8_t flags, context_valid;
    uint8_t ack_count, ack_capacity, packet_capacity;
    uint8_t reply_capacity;
    uint8_t ack_history[MM_ACK_HISTORY][MM_ACK_ENTRY_SIZE];
    uint8_t reply[MM_REPLY_MAX_SIZE];
} mm_transport_stream;
typedef struct {
    void *user;
    void *(*allocate)(void *user, size_t bytes);
    void (*release)(void *user, void *ptr);
    int (*send)(void *user, uint8_t origin, const uint8_t *reply, uint16_t bytes);
    int (*handle)(void *user, const uint8_t *data, uint16_t bytes, uint16_t crc,
                  uint8_t reply_capacity, uint8_t *reply, uint8_t *reply_bytes);
    int (*decode)(void *user, void **state, const uint8_t *input, uint16_t bytes,
                  uint8_t *output, uint32_t capacity, uint32_t *output_bytes);
    void (*end)(void *user, void **state);
} mm_transport_platform;
typedef struct {
    mm_transport_platform platform;
    mm_transport_stream message_streams[2];
    uint32_t nack_count;
    uint16_t max_record;
    uint8_t nack_reason, endpoint, ready;
} mm_transport;
int mm_transport_init(mm_transport *, const mm_transport_platform *, uint8_t endpoint, uint16_t max_record);
void mm_transport_dispose(mm_transport *);
uint32_t mm_transport_receive(mm_transport *, uint8_t origin, uint8_t sequence,
                              uint8_t flags, const uint8_t *, uint16_t bytes,
                              uint8_t reply_capacity);
void mm_transport_abort(mm_transport *, uint8_t origin);
void mm_transport_reply_capacity_hint(mm_transport *, uint8_t capacity);
uint16_t mm_transport_crc(const uint8_t *, uint16_t bytes);
#endif
