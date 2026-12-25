#include "cfw.h"

int cfw_link_up(void) {
    const uint8_t *monitor = (const uint8_t *)fw_link_monitor();
    return monitor && *(const volatile uint8_t *)(monitor + LINK_MONITOR_CONNECTED) != 0;
}

void cfw_applist_show(void *view) {
    if (cfw_link_up()) return;
    fw_applist_show(view);
}

void cfw_board_show(void *view) {
    if (cfw_link_up()) return;
    fw_board_show(view);
}
