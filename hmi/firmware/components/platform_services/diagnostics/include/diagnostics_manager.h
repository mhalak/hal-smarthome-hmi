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
typedef struct {
    hmi_component_state_t system,graphics,configuration,communication,registry;
    hmi_diag_transport_t transport;
    hmi_diag_link_state_t source;
    bool uptime_known,heap_known,comm_known;
    bool wifi_ready,mqtt_connected;
    uint64_t uptime_ms;
    size_t heap_free_bytes,heap_min_bytes;
    uint32_t updates_accepted,updates_rejected,heartbeats,rtu_crc_errors,mqtt_bad_payload,gmr_write_failures;
    char version[HMI_DIAG_VERSION_CAP];
} hmi_diag_status_t;
typedef struct {
    hmi_diag_status_t status;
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
hmi_diag_result_t diagnostics_connectivity(hmi_diagnostics_t *d,bool *wifi,bool *mqtt);
#ifdef __cplusplus
}
#endif
#endif
