#include "protobuf.h"
#include "memory.h"

static unsigned pb_varint_size(unsigned value) {
    unsigned size = 1;
    while (value >= 0x80u) {
        value >>= 7;
        size++;
    }
    return size;
}

static unsigned pb_write_varint(unsigned char *p, unsigned value) {
    unsigned size = 0;
    do {
        unsigned char byte = (unsigned char)(value & 0x7fu);
        value >>= 7;
        p[size++] = (unsigned char)(byte | (value ? 0x80u : 0u));
    } while (value);
    return size;
}

static unsigned pb_append_bytes_field(unsigned char *buf, unsigned len,
                                      unsigned capacity, unsigned field_number,
                                      const unsigned char *data, unsigned data_len) {
    unsigned tag = (field_number << 3) | 2u;
    unsigned tag_size = pb_varint_size(tag);
    unsigned len_size = pb_varint_size(data_len);

    if (len > capacity) return len;
    unsigned remaining = capacity - len;
    if (tag_size > remaining) return len;
    remaining -= tag_size;
    if (len_size > remaining) return len;
    remaining -= len_size;
    if (data_len > remaining) return len;

    unsigned char *p = buf + len;
    p += pb_write_varint(p, tag);
    p += pb_write_varint(p, data_len);
    memcpy(p, data, data_len);
    return len + tag_size + len_size + data_len;
}
