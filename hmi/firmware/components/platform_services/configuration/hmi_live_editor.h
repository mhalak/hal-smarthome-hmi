#ifndef HMI_LIVE_EDITOR_H
#define HMI_LIVE_EDITOR_H
#include "hmi_live_config.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HMI_LIVE_WIFI_SSID, HMI_LIVE_WIFI_PASS, HMI_LIVE_MQTT_URI,
    HMI_LIVE_MQTT_USER, HMI_LIVE_MQTT_PASS, HMI_LIVE_MQTT_CID,
    HMI_LIVE_HEARTBEAT_MS, HMI_LIVE_TOPIC_HB, HMI_LIVE_TOPIC_PV,
    HMI_LIVE_TOPIC_GRID, HMI_LIVE_TOPIC_HOUSE, HMI_LIVE_FIELD_COUNT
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
/* Empty password means retain the original saved password, if available.
 * No existing plaintext password is copied to the GUI. */
bool hmi_live_editor_set(hmi_live_field_t field,const char *text);
hmi_live_edit_result_t hmi_live_editor_apply(void);
void hmi_live_editor_cancel(void);
#ifdef __cplusplus
}
#endif
#endif
