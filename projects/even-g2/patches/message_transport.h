#pragma once
#include <stdint.h>

#define CFW_MESSAGE_SID 0xf0u
#define CFW_MESSAGE_LEFT 1u
#define CFW_MESSAGE_RIGHT 2u
#define CFW_MESSAGE_BOTH (CFW_MESSAGE_LEFT | CFW_MESSAGE_RIGHT)
#define CFW_MESSAGE_ACK 1u
#define CFW_MESSAGE_NACK 3u
#define CFW_MESSAGE_REPLY 5u
#define CFW_MESSAGE_COMPRESSED 4u
#define CFW_MESSAGE_RESET_CONTEXT 8u
#define CFW_MESSAGE_MAX 65535u
#define CFW_MESSAGE_RESET 0x80u
#define CFW_MESSAGE_END 0x40u
#define CFW_ACK_HISTORY 3u
#define CFW_ACK_ENTRY_SIZE 7u
#define CFW_REPLY_HDR_SIZE 5u
#define CFW_REPLY_MAX_SIZE 255u

typedef struct {
    uint8_t *buffer;
    void *inflater;
    uint16_t size, used, message_id, checksum;
    uint8_t length_bytes, active, next_sequence, stream_id, options;
    uint8_t flags, context_valid;
    uint8_t ack_count, ack_capacity, packet_capacity;
    uint8_t reply_capacity;
    uint8_t ack_history[CFW_ACK_HISTORY][CFW_ACK_ENTRY_SIZE];
    uint8_t reply[CFW_REPLY_MAX_SIZE];
    uint8_t *held;
    uint16_t held_size, held_id, held_checksum;
    uint8_t held_flags;
} cfw_message_stream;

typedef struct {
    uint32_t probe;
    uint32_t measured;
    uint32_t offset;
    uint8_t probing;
    uint8_t known;
    uint8_t delay;
} cfw_lens_clock;
int cfw_message_received(const uint8_t *data, uint16_t size, uint16_t checksum, uint32_t start,
                         uint8_t reply_cap, uint8_t *reply, uint8_t *reply_len);
uint32_t cfw_receive_packet(uint8_t pipe, const uint8_t *packet, uint16_t length);
uint32_t cfw_message_bridge_received(uint32_t app_id, const uint8_t *data,
                                     uint32_t length, uint16_t event);
