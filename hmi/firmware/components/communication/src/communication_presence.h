#pragma once
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define HMI_PRESENCE_LIVE 1
#endif
#endif
#ifndef HMI_PRESENCE_LIVE
#define HMI_PRESENCE_LIVE 0
#endif
#if HMI_PRESENCE_LIVE
#include "gmr_presence.h"
#include "communication_energy_update.h"
#ifndef HMI_DISPLAY_AREA
#define HMI_DISPLAY_AREA ""
#endif
#define PRESENCE_TOPIC "hmi/display/presence/" HMI_DISPLAY_AREA
#ifdef __cplusplus
enum class PresenceValue { Unknown, Occupied, Vacant };
bool presence_parse(const uint8_t *, size_t, energy_update_scratch_t *, PresenceValue *);
#endif
#endif
