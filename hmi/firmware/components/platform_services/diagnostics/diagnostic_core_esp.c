#include "diagnostic_core_esp.h"

#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static RTC_NOINIT_ATTR hmi_dcore_retained_t retained;
static hmi_dcore_t core;
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;

static bool monotonic_clock(void *context, uint64_t *ms)
{
    (void)context;
    const int64_t us = esp_timer_get_time();
    if (us < 0) return false;
    *ms = (uint64_t)us / 1000;
    return true;
}

/* Bounded critical sections: every core operation is short, copy-only and allocation-free. */
static void lock(void *context) { (void)context; portENTER_CRITICAL(&guard); }
static void unlock(void *context) { (void)context; portEXIT_CRITICAL(&guard); }

static hmi_dcore_reset_t reset_category(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return HMI_DCORE_RESET_POWER_ON;
    case ESP_RST_SW: return HMI_DCORE_RESET_SOFTWARE;
    case ESP_RST_PANIC: return HMI_DCORE_RESET_PANIC;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return HMI_DCORE_RESET_WATCHDOG;
    case ESP_RST_BROWNOUT: return HMI_DCORE_RESET_BROWNOUT;
    default: return HMI_DCORE_RESET_UNSUPPORTED;   /* external pin, deep sleep, USB and others: not trusted */
    }
}

void diagnostic_core_early_init(void)
{
    hmi_dcore_config_t config = {0};
    config.clock = monotonic_clock;
    config.lock = lock;
    config.unlock = unlock;
    config.retained = &retained;
    config.reset = reset_category();
    (void)hmi_dcore_init(&core, &config);
}

hmi_dcore_t *diagnostic_core_global(void)
{
    return &core;
}
