#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static uint8_t storage[4128];
static uint8_t *buffer, *storage_slot = storage;
static uint32_t used, calls;

static uint32_t stock_receive(const uint8_t *packet, uint16_t length) {
    (void)packet;
    calls++;
    return length;
}

#define FILE_RECEIVE_HOST_TEST
#define FILE_FW_RECEIVE stock_receive
#define FILE_RX_BUFFER buffer
#define FILE_RX_USED used
#define FILE_RX_STORAGE storage_slot
#include "file_receive.c"

int main(void) {
    uint8_t data[10] = {0xaa, 0x21, 1, 2, 1, 1, 0xc5, 0};
    uint8_t command[11] = {0xaa, 0x21, 2, 3, 1, 1, 0xc4, 0, 1};

    used = 4096;
    assert(file_receive_hook(data, 10) == 10 && calls == 1);
    assert(buffer == storage && used == 0);

    used = 232;
    assert(file_receive_hook(data, 10) == 10 && calls == 2);
    assert(buffer == storage && used == 232);

    buffer = 0;
    assert(file_receive_hook(command, 11) == 11 && calls == 3);
    assert(buffer == 0 && used == 232);

    assert(file_receive_hook(data, 6) == 6 && calls == 4);
    assert(buffer == 0);

    storage_slot = 0;
    assert(file_receive_hook(data, 10) == 10 && calls == 5);
    assert(buffer == 0);

    puts("PASS: file receiver takes its buffer back for a data packet only when it has none");
    return 0;
}
