#include <stdint.h>
#include "cfw_context.h"

#ifndef FILE_RECEIVE_HOST_TEST
#define FILE_FW_RECEIVE ((uint32_t (*)(const uint8_t *packet, uint16_t length))0x004e4601U)
#define FILE_RX_BUFFER  (*(uint8_t *volatile *)0x200778a0U)
#define FILE_RX_USED    (*(volatile uint32_t *)0x2007789cU)
#define FILE_RX_STORAGE (*(uint8_t *volatile *)0x20000a64U)
#endif

#define FILE_PACKET_HEADER 8u
#define FILE_DATA_SID      0xc5u

CFW_CAVE uint32_t file_receive_hook(const uint8_t *packet, uint16_t length) {
    if (length >= FILE_PACKET_HEADER && packet[6] == FILE_DATA_SID && FILE_RX_BUFFER == 0) {
        FILE_RX_USED = 0;
        FILE_RX_BUFFER = FILE_RX_STORAGE;
    }
    return FILE_FW_RECEIVE(packet, length);
}
