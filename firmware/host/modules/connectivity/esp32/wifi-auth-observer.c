#include "xsmc.h"
#include <stdbool.h>
#include "esp_event.h"
#include "esp_wifi.h"

static bool observing;
static bool auth_timed_out;

static void observe_disconnect(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    (void)arg;
    (void)base;
    (void)event;
    const wifi_event_sta_disconnected_t *disconnect = data;
    __atomic_store_n(&auth_timed_out, disconnect && disconnect->reason == WIFI_REASON_AUTH_EXPIRE, __ATOMIC_RELAXED);
}

void xs_stackchan_wifi_auth_observer_begin(xsMachine *the)
{
    (void)the;
    __atomic_store_n(&auth_timed_out, false, __ATOMIC_RELAXED);
    if (!observing) {
        observing = ESP_OK == esp_event_handler_register(
            WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, observe_disconnect, NULL);
    }
}

void xs_stackchan_wifi_auth_observer_timed_out(xsMachine *the)
{
    xsmcSetBoolean(xsResult, __atomic_load_n(&auth_timed_out, __ATOMIC_RELAXED));
}
