#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One per MQTT task. ESP-MQTT resets the buffered byte count between
 * packets and before every new session. A short socket poll only gives
 * control back to the task so queued button events can run. */
typedef struct {
    uint32_t started_ms;
    uint32_t progress_ms;
} hmi_mqtt_rx_t;

static inline bool hmi_mqtt_rx_progress(hmi_mqtt_rx_t *rx, size_t before,
                                        size_t after, uint32_t now_ms)
{
    if (before == 0) {
        rx->started_ms = rx->progress_ms = now_ms;
        return true;
    }
    if (now_ms - rx->progress_ms >= 3000u || now_ms - rx->started_ms >= 10000u)
        return false;
    if (after > before) rx->progress_ms = now_ms;
    return true;
}
