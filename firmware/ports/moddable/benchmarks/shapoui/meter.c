#include "xsAll.h"
#include "xsmc.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_driver_usb_serial_jtag/include/driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>
void xs_ui_now(xsMachine* the) {
    xsmcSetNumber(xsResult, (double)esp_timer_get_time());
}
void xs_ui_report(xsMachine* the) {
    char line[240];
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = { .tx_buffer_size=512, .rx_buffer_size=512 };
        usb_serial_jtag_driver_install(&config);
    }
    snprintf(line, sizeof(line), "UIT %s ram=%u ps=%u stack=%u slotsB=%u chunksB=%u\r\n", xsmcToString(xsArg(0)),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        (unsigned)uxTaskGetStackHighWaterMark(NULL),
        (unsigned)(the->currentHeapCount * sizeof(txSlot)), (unsigned)the->currentChunksSize);
    usb_serial_jtag_write_bytes(line, strlen(line), pdMS_TO_TICKS(100));
}