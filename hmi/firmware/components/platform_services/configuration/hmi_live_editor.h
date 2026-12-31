#ifndef HMI_LIVE_EDITOR_H
#define HMI_LIVE_EDITOR_H
#include "hmi_live_config.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HMI_LIVE_WIFI_SSID, HMI_LIVE_WIFI_PASS, HMI_LIVE_MQTT_URI,
    HMI_LIVE_MQTT_USER, HMI_LIVE_MQTT_PASS, HMI_LIVE_MQTT_CID,
    HMI_LIVE_HEARTBEAT_MS, HMI_LIVE_TOPIC_ENERGY,   /* source timeout, energy update topic (#104) */
    HMI_LIVE_FIELD_COUNT
} hmi_live_field_t;
typedef enum {
    HMI_LIVE_EDIT_SAVED, HMI_LIVE_EDIT_INVALID, HMI_LIVE_EDIT_RETRY,
    HMI_LIVE_EDIT_RECOVERY
} hmi_live_edit_result_t;

/* Composition root binds once before graphics startup. All subsequent calls
 * are serialized by the GUI thread. The editor holds secrets privately. */
void hmi_live_editor_bind(const hmi_storage_port_t *port);
hmi_live_config_status_t hmi_live_editor_begin(void);
size_t hmi_live_editor_limit(hmi_live_field_t field);
bool hmi_live_editor_has_secret(hmi_live_field_t field);
/* Borrowed until next editor operation; secret fields always return "". */
const char *hmi_live_editor_text(hmi_live_field_t field);
/* Empty password retains the session baseline (saved or staged import), if available.
 * No existing plaintext password is copied to the GUI. */
bool hmi_live_editor_set(hmi_live_field_t field,const char *text);
/* HIM1 + canonical HLC3 record + IEEE CRC32 (little endian), fixed size. A frame
 * holding an older V1 (HLC1) or V2 (HLC2) record is also accepted: its connection
 * settings are staged and its per-signal topics are dropped.
 * Only stages into an open GUI-owned session, no storage or network writes.
 * Rejects invalid frames without modifying any draft. The caller must gate
 * receipt on physical user authorization; CRC is not authentication.
 * Caller wipes the input buffer after use and refreshes non-secret fields. */
#define HMI_LIVE_IMPORT_SIZE (4u+sizeof(hmi_live_config_t)+4u)
#define HMI_LIVE_IMPORT_V1_SIZE (4u+HMI_LIVE_CONFIG_V1_SIZE+4u)
#define HMI_LIVE_IMPORT_V2_SIZE (4u+HMI_LIVE_CONFIG_V2_SIZE+4u)
bool hmi_live_editor_stage_import(const uint8_t *frame,size_t size);
/* GUI-thread only. NULL/0 prepares the port and discards queued input.
 * Otherwise read at most capacity bytes without blocking. Negative means failure. */
typedef int (*hmi_import_read_fn)(uint8_t *out,size_t capacity);
typedef enum { HMI_IMPORT_WAIT,HMI_IMPORT_READY,HMI_IMPORT_ERROR,HMI_IMPORT_TIMEOUT } hmi_import_result_t;
void hmi_import_bind(hmi_import_read_fn read_bytes);
bool hmi_import_start(void);
hmi_import_result_t hmi_import_poll(uint32_t elapsed_ms);
void hmi_import_stop(void);
hmi_live_edit_result_t hmi_live_editor_apply(void);
bool hmi_live_editor_saved(bool wifi);
hmi_live_edit_result_t hmi_live_editor_apply_section(bool wifi);
typedef enum { HMI_LIVE_EDIT_WIFI, HMI_LIVE_EDIT_MQTT, HMI_LIVE_EDIT_SENSORS } hmi_live_edit_group_t;
hmi_live_edit_result_t hmi_live_editor_apply_group(hmi_live_edit_group_t group);
/* Start or poll a scan. -2 means working, -1 means failed, >=0 is count. */
typedef int (*hmi_live_scan_fn)(bool start,char (*ssids)[33],size_t capacity);
void hmi_live_editor_bind_scanner(hmi_live_scan_fn scanner);
int hmi_live_editor_scan(bool start,char (*ssids)[33],size_t capacity);
typedef enum {
    HMI_TEST_WIFI, HMI_TEST_MQTT, HMI_TEST_MODBUS
} hmi_live_test_t;
typedef enum {
    HMI_TEST_UNAVAILABLE, HMI_TEST_DISCONNECTED, HMI_TEST_CONNECTED
} hmi_live_test_result_t;
typedef hmi_live_test_result_t (*hmi_live_test_fn)(hmi_live_test_t);
void hmi_live_editor_bind_test(hmi_live_test_fn test);
hmi_live_test_result_t hmi_live_editor_test(hmi_live_test_t connection);
void hmi_live_editor_cancel(void);
hmi_live_config_status_t hmi_live_editor_link(hmi_live_link_t *link);
void hmi_live_editor_bind_rtu(bool available);
bool hmi_live_editor_rtu_available(void);
hmi_record_outcome_t hmi_live_editor_apply_link(const hmi_live_link_t *previous,const hmi_live_link_t *next);
#ifdef __cplusplus
}
#endif
#endif
