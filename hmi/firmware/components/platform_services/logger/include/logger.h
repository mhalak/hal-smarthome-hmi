#ifndef HMI_LOGGER_H
#define HMI_LOGGER_H
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { HMI_LOG_TEXT_CAP = 160 };
typedef enum {
    HMI_LOG_DEBUG = 1, HMI_LOG_INFO, HMI_LOG_WARNING, HMI_LOG_ERROR
} hmi_log_level_t;
typedef enum {
    HMI_LOG_WRITTEN, HMI_LOG_FILTERED, HMI_LOG_INVALID, HMI_LOG_SINK_ERROR
} hmi_log_result_t;
typedef struct {
    hmi_log_level_t level;
    uint8_t component; /* Nonzero component group. */
    bool timestamp_known, truncated;
    uint64_t timestamp_ms;
    char text[HMI_LOG_TEXT_CAP];
} hmi_log_record_t;

typedef bool (*hmi_log_sink_t)(void *context, const hmi_log_record_t *record);
typedef bool (*hmi_log_clock_t)(void *context, uint64_t *ms);
typedef struct {
    hmi_log_sink_t sink;
    hmi_log_clock_t clock;
    void *context;
    hmi_log_level_t minimum;
} hmi_logger_t;

/* Caller-owned storage. Initialize before publishing to other tasks.
 * Immutable after initialization; clock and sink must be task-thread-safe.
 * Sink receives a borrowed record only for the duration of the call.
 * Synchronous best-effort output; never use from ISR or panic handlers.
 * No allocation, locks or formatted input in the portable core. */
bool logger_init(hmi_logger_t *logger, hmi_log_sink_t sink, hmi_log_clock_t clock,
                 void *context, hmi_log_level_t minimum);
hmi_log_result_t logger_write(const hmi_logger_t *logger, hmi_log_level_t level,
                             uint8_t component, const char *text);

/* Firmware lifetime instance: initialize once from app_main before other tasks.
 * Global access before initialization returns an inactive logger. */
void logger_early_init(void);
const hmi_logger_t *logger_global(void);

#ifdef __cplusplus
}
#endif
#endif
