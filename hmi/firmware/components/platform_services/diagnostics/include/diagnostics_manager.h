#ifndef HMI_DIAGNOSTICS_MANAGER_H
#define HMI_DIAGNOSTICS_MANAGER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { HMI_DIAG_MAX_ERRORS=16,HMI_DIAG_VERSION_CAP=32 };
typedef enum { HMI_DIAG_OK=0,HMI_DIAG_BAD_ARGUMENT,HMI_DIAG_NOT_FOUND,HMI_DIAG_CAPACITY,HMI_DIAG_OUT_OF_ORDER } hmi_diag_result_t;
typedef enum { HMI_DIAG_SYSTEM=1,HMI_DIAG_CONFIGURATION,HMI_DIAG_GRAPHICS,HMI_DIAG_COMMUNICATION,HMI_DIAG_REGISTRY } hmi_diag_source_t;
enum { HMI_DIAG_ERR_BOOT=1,HMI_DIAG_ERR_SOURCE_LOST=2,HMI_DIAG_ERR_DIRECTORY_LAYOUT=3,HMI_DIAG_ERR_TASK=4 };
typedef enum { HMI_DIAG_INFO=1,HMI_DIAG_WARNING,HMI_DIAG_ERROR,HMI_DIAG_CRITICAL } hmi_diag_severity_t;
typedef enum { HMI_COMPONENT_OFF=0,HMI_COMPONENT_STARTING,HMI_COMPONENT_READY,HMI_COMPONENT_DEGRADED,HMI_COMPONENT_FAILED,HMI_COMPONENT_DISABLED } hmi_component_state_t;
typedef enum { HMI_DIAG_NO_TRANSPORT=0,HMI_DIAG_RTU,HMI_DIAG_MQTT } hmi_diag_transport_t;
typedef enum { HMI_DIAG_SOURCE_UNKNOWN=0,HMI_DIAG_SOURCE_NO_DATA,HMI_DIAG_SOURCE_ALIVE,HMI_DIAG_SOURCE_LOST } hmi_diag_link_state_t;
typedef struct {
    hmi_diag_source_t source;
    uint32_t code;
    hmi_diag_severity_t severity;
    uint32_t count;
    uint64_t first_ms,last_ms;
} hmi_diag_error_t;
typedef enum { HMI_DIAG_RESET_UNKNOWN=0,HMI_DIAG_RESET_POWER_ON,HMI_DIAG_RESET_SOFTWARE,
    HMI_DIAG_RESET_PANIC,HMI_DIAG_RESET_INT_WDT,HMI_DIAG_RESET_TASK_WDT,HMI_DIAG_RESET_OTHER_WDT,
    HMI_DIAG_RESET_BROWNOUT,HMI_DIAG_RESET_EXTERNAL,HMI_DIAG_RESET_DEEP_SLEEP,
    HMI_DIAG_RESET_OTHER } hmi_diag_reset_t;
enum { HMI_DIAG_TASK_NAME_CAP=16,HMI_DIAG_CORES=2 };
/* Performance and resource metrics. Every group has its own "known" flag: an
 * unmeasured group is zeroed on publication, so zero is never mistaken for a
 * measurement. Times are monotonic; "x10" values carry one decimal digit. */
typedef struct {
    bool graphics_known;            /* LVGL refresh statistics */
    uint32_t fps_x10;               /* completed refresh cycles per second over the last full window, x10 */
    uint32_t render_avg_us,render_max_us;   /* refresh duration over the same window */
    uint32_t render_worst_us;       /* longest refresh since boot */
    uint32_t slow_frames;           /* refreshes slower than 33 ms since boot (saturating) */
    uint64_t frames_total;          /* refresh cycles since boot */
    bool largest_known;             /* largest-block walks only while System health is open */
    bool memory_known;              /* internal RAM */
    size_t internal_free,internal_min,internal_largest;
    bool psram_known;               /* false when no external RAM is mapped */
    size_t psram_free,psram_min,psram_largest;
    bool cpu_known;                 /* needs FreeRTOS run-time statistics and two samples */
    uint8_t cpu_load_pct[HMI_DIAG_CORES];  /* 100 - idle share per core */
    uint8_t busiest_pct;            /* busiest non-idle task, share of one core */
    char busiest_task[HMI_DIAG_TASK_NAME_CAP];
    bool stack_known;
    size_t stack_min_free_bytes;    /* smallest remaining stack of any task ever */
    char stack_min_task[HMI_DIAG_TASK_NAME_CAP];
    uint32_t task_count;
    bool reset_known;
    hmi_diag_reset_t reset_reason;
    uint32_t status_period_max_ms;  /* longest gap between two status publications (0 until two samples) */
    bool rate_known;                /* accepted-update rate needs two communication samples */
    uint32_t updates_per_s_x10;
    bool update_age_known;          /* at least one signal has ever been received */
    uint64_t update_age_ms;         /* time since the newest accepted signal */
} hmi_diag_perf_t;
typedef struct {
    hmi_component_state_t system,graphics,configuration,communication,registry;
    hmi_diag_transport_t transport;
    hmi_diag_link_state_t source;
    bool uptime_known,heap_known,comm_known;
    bool wifi_ready,mqtt_connected;
    int32_t wifi_rssi; /* dBm, zero if unavailable */
    uint64_t wifi_loss_ms,mqtt_loss_ms; /* Monotonic time of the last established-link loss. */
    uint32_t radio_restarts;
    uint8_t wifi_channel,wifi_reason,join_reason;
    int64_t utc_ms; /* Positive only when synchronized. */
    uint64_t uptime_ms;
    size_t heap_free_bytes,heap_min_bytes;
    uint32_t updates_accepted,updates_rejected,heartbeats,rtu_crc_errors,mqtt_bad_payload,gmr_write_failures;
    uint32_t rtu_frames_ok,rtu_bad_frames,mqtt_messages,mqtt_sessions,mqtt_dropped_disconnected;
    hmi_diag_perf_t perf;
    char version[HMI_DIAG_VERSION_CAP];
} hmi_diag_status_t;
enum { HMI_DIAG_LINK_CAP=32 };
typedef enum { HMI_LINK_WIFI, HMI_LINK_BROKER, HMI_LINK_SOURCE } hmi_link_layer_t;
typedef enum { HMI_LINK_WAITING, HMI_LINK_UP, HMI_LINK_DOWN, HMI_LINK_RETRY, HMI_LINK_RESTART } hmi_link_kind_t;
typedef struct {
    uint64_t at_ms,duration_ms;
    hmi_link_layer_t layer;
    hmi_link_kind_t kind;
    uint8_t detail; /* Wi-Fi reason on failure, channel on connection. */
} hmi_diag_link_event_t;
typedef struct {
    unsigned count;
    uint64_t since_ms[3]; /* Current state of each layer, independent of eviction. */
    hmi_diag_link_event_t events[HMI_DIAG_LINK_CAP]; /* Newest first, this boot. */
} hmi_diag_links_t;
typedef struct {
    hmi_diag_status_t status;
    hmi_diag_links_t links;
    size_t active_count;
    uint32_t dropped_reports;
    hmi_diag_error_t errors[HMI_DIAG_MAX_ERRORS];
} hmi_diag_snapshot_t;
typedef struct hmi_diagnostics hmi_diagnostics_t;
/* Manager-owned bounded storage. All operations are thread-safe except
 * destruction (owner must stop readers/writers). No credentials, I/O,
 * callbacks or dynamic allocation after creation. Timestamps are monotonic
 * boot-relative; zero is a valid timestamp. A repeated report records an
 * occurrence, not a poll; owners report transitions/events, not every tick. */
/* Firmware lifetime singleton; never destroy. */
hmi_diagnostics_t *diagnostics_global(void);
hmi_diagnostics_t *diagnostics_create(void);
void diagnostics_destroy(hmi_diagnostics_t *d);
/* UI demand only. The diagnostics task owns all sampling. */
void diagnostics_request_details(hmi_diagnostics_t *d,bool enabled);
bool diagnostics_details_requested(hmi_diagnostics_t *d);
hmi_diag_result_t diagnostics_report(hmi_diagnostics_t *d,hmi_diag_source_t source,
    uint32_t code,hmi_diag_severity_t severity,uint64_t now_ms);
hmi_diag_result_t diagnostics_clear(hmi_diagnostics_t *d,hmi_diag_source_t source,uint32_t code);
/* Copy all active errors. On insufficient capacity only written is changed. */
hmi_diag_result_t diagnostics_query_active(hmi_diagnostics_t *d,hmi_diag_error_t *out,size_t cap,size_t *written);
/* Single status producer (System Manager); atomic replacement. */
hmi_diag_result_t diagnostics_publish_status(hmi_diagnostics_t *d,const hmi_diag_status_t *status);
hmi_diag_result_t diagnostics_snapshot(hmi_diagnostics_t *d,hmi_diag_snapshot_t *out);
/* Status-bar visibility: MQTT requires a ready Wi-Fi link, subscribed broker
 * session, and a fresh source heartbeat. No icons for unknown or RTU status. */
typedef struct {
    bool enabled, wifi, mqtt;
    int32_t rssi; /* dBm, zero until a current reading is available */
} hmi_diag_connectivity_t;
hmi_diag_result_t diagnostics_connectivity(hmi_diagnostics_t *d,hmi_diag_connectivity_t *out);
#ifdef __cplusplus
}
#endif
#endif
