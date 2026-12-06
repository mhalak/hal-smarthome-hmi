#include "logger.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stddef.h>

static hmi_logger_t global_logger;

static bool monotonic_clock(void *context, uint64_t *ms)
{
    (void)context;
    int64_t us = esp_timer_get_time();
    if (us < 0) {
        return false;
    }
    *ms = (uint64_t)us / 1000;
    return true;
}

static bool console_sink(void *context, const hmi_log_record_t *record)
{
    (void)context;
    /* ESP-IDF keeps its configured console routing, timestamp and level policy.
     * It does not report delivery or physical UART connectivity. */
    const char *suffix = record->truncated ? " [truncated]" : "";
    switch (record->level) {
    case HMI_LOG_DEBUG:
        ESP_LOGD("hmi", "group=%02x %s%s", (unsigned)record->component, record->text, suffix);
        break;
    case HMI_LOG_INFO:
        ESP_LOGI("hmi", "group=%02x %s%s", (unsigned)record->component, record->text, suffix);
        break;
    case HMI_LOG_WARNING:
        ESP_LOGW("hmi", "group=%02x %s%s", (unsigned)record->component, record->text, suffix);
        break;
    case HMI_LOG_ERROR:
        ESP_LOGE("hmi", "group=%02x %s%s", (unsigned)record->component, record->text, suffix);
        break;
    default:
        return false;
    }
    return true;
}

void logger_early_init(void)
{
    (void)logger_init(&global_logger, console_sink, monotonic_clock, NULL, HMI_LOG_DEBUG);
}

const hmi_logger_t *logger_global(void)
{
    return &global_logger;
}
