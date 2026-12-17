#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    HMI_WIFI_HIDDEN, HMI_WIFI_OFFLINE, HMI_WIFI_UNKNOWN,
    HMI_WIFI_WEAK, HMI_WIFI_FAIR, HMI_WIFI_GOOD, HMI_WIFI_STRONG
} hmi_wifi_level_t;

/* First reading uses the nominal dBm thresholds. Once connected, keep
 * the current level within 1 dB of a boundary to avoid icon chatter. */
static inline hmi_wifi_level_t hmi_wifi_level(hmi_wifi_level_t previous,
                                             bool enabled, bool ready, int32_t rssi)
{
    if (!enabled) return HMI_WIFI_HIDDEN;
    if (!ready) return HMI_WIFI_OFFLINE;
    if (rssi >= 0 || rssi <= -128) return HMI_WIFI_UNKNOWN;

    static const int cut[] = {-80, -70, -60};
    hmi_wifi_level_t level = HMI_WIFI_WEAK;
    for (unsigned i = 0; i < sizeof(cut) / sizeof(cut[0]); ++i) {
        int threshold = cut[i];
        if (previous >= HMI_WIFI_WEAK) threshold += previous > level ? -1 : 2;
        if (rssi < threshold) break;
        level = (hmi_wifi_level_t)(level + 1);
    }
    return level;
}
