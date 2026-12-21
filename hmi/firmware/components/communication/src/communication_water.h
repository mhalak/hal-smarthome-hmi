#pragma once
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#if CONFIG_HMI_ENABLE_WATER && (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_MAIN_VALVE_CONTROL) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define HMI_WATER_LIVE 1
#endif
#endif
#ifndef HMI_WATER_LIVE
#define HMI_WATER_LIVE 0
#endif
#if HMI_WATER_LIVE
#include "gmr_water.h"
#include "communication_energy_update.h"
#define WATER_TOPIC "hmi/water"
#ifdef __cplusplus
bool water_parse(const uint8_t *,size_t,energy_update_scratch_t *,gmr_water_t *);
#endif
#endif
