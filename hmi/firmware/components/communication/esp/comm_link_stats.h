#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Protected by the communication lock. Track complete, non-retained
 * publishes across samples, never across MQTT sessions. */
typedef struct {
    uint64_t last_ms;
    int32_t peak_ms;
    bool seen;
} comm_rx_stats_t;

static inline void comm_rx_reset(comm_rx_stats_t *rx)
{
    rx->seen = false;
    rx->peak_ms = -1;
}

static inline int32_t comm_rx_age(const comm_rx_stats_t *rx, uint64_t now)
{
    if (!rx->seen || now < rx->last_ms) return -1;
    const uint64_t elapsed = now - rx->last_ms;
    return elapsed > INT32_MAX ? INT32_MAX : (int32_t)elapsed;
}

static inline void comm_rx_note(comm_rx_stats_t *rx, uint64_t now, bool retained)
{
    if (retained) return;
    const int32_t interval = comm_rx_age(rx, now);
    if (interval > rx->peak_ms) rx->peak_ms = interval;
    rx->last_ms = now;
    rx->seen = true;
}

static inline int32_t comm_rx_take_peak(comm_rx_stats_t *rx)
{
    const int32_t peak = rx->peak_ms;
    rx->peak_ms = -1;
    return peak;
}

/* RAM only. Count transitions out of an established IP or MQTT session once,
 * even when a Wi-Fi loss is followed by a second, MQTT-level notification. */
typedef struct {
    uint32_t ip_losses, mqtt_losses, last_s;
    uint64_t wifi_loss_ms, mqtt_loss_ms;
    int loss_reason, join_reason;
    uint8_t channel;
    int rssi, wifi_reason, socket_errno, pending_errno;
    bool link_first;
} comm_link_history_t;

static inline void comm_link_end(comm_link_history_t *h, bool ip_lost, bool mqtt_lost,
                                 uint64_t now, int rssi, int reason)
{
    if (ip_lost) {
        ++h->ip_losses;
        h->wifi_loss_ms=now;
        h->loss_reason=reason;
        h->join_reason=0;
        h->channel=0;
    } else if (reason) {
        h->join_reason=reason;
    }
    if (mqtt_lost) {
        ++h->mqtt_losses;
        h->mqtt_loss_ms=now;
        h->last_s = (uint32_t)(now / 1000);
        h->link_first = ip_lost;
        h->rssi = rssi;
        h->wifi_reason = reason;
        h->socket_errno = h->pending_errno;
    }
    h->pending_errno = 0;
}
