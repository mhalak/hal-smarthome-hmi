#include "logger.h"
#include <stddef.h>

static bool valid_level(hmi_log_level_t level)
{
    return level >= HMI_LOG_DEBUG && level <= HMI_LOG_ERROR;
}

bool logger_init(hmi_logger_t *logger, hmi_log_sink_t sink, hmi_log_clock_t clock,
                 void *context, hmi_log_level_t minimum)
{
    if (!logger || !sink || !valid_level(minimum)) {
        return false;
    }
    *logger = (hmi_logger_t){sink, clock, context, minimum};
    return true;
}

hmi_log_result_t logger_write(const hmi_logger_t *logger, hmi_log_level_t level,
                             uint8_t component, const char *text)
{
    if (!logger || !logger->sink || !valid_level(level) || !component || !text || !*text) {
        return HMI_LOG_INVALID;
    }
    if (level < logger->minimum) {
        return HMI_LOG_FILTERED;
    }

    hmi_log_record_t record = {.level = level, .component = component};
    size_t i = 0;
    while (i < HMI_LOG_TEXT_CAP - 1 && text[i]) {
        record.text[i] = text[i];
        ++i;
    }
    record.truncated = text[i] != '\0';
    uint64_t now = 0;
    if (logger->clock && logger->clock(logger->context, &now)) {
        record.timestamp_known = true;
        record.timestamp_ms = now;
    }
    return logger->sink(logger->context, &record) ? HMI_LOG_WRITTEN : HMI_LOG_SINK_ERROR;
}
