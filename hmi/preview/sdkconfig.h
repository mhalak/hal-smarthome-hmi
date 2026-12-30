/* Host preview stand-in for the ESP-IDF generated header: bench variant. */
#pragma once
#define CONFIG_HMI_DEVELOPMENT_SIMULATOR 1
/* Same value as the firmware default (10 Hz). */
#define CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS 100

#define CONFIG_HMI_ENABLE_WATER 1
/* Synthetic start of cumulative meter history, after an older installation. */
#define HMI_WATER_FIRST_STAMP "202610151200"
#define HMI_WATER_FIRST_LITRES 1000
