#ifndef HMI_LIVE_CONFIG_H
#define HMI_LIVE_CONFIG_H
#include "hmi_record_store.h"
#ifdef __cplusplus
extern "C" {
#endif

/* V3 wire record: fixed-width ASCII fields, all NUL-terminated and zero-filled
 * after the first NUL. No native integers, pointers or platform padding.
 * Contains secrets: never publish, log or copy into the registry.
 * t_energy is the one MQTT topic carrying every energy value as
 * smarthome.energy.update/1 (#104); empty = no data yet.
 * Older records share the first HMI_LIVE_CONFIG_COMMON_SIZE bytes (version to
 * mqtt_cid) and then held one topic per signal: V1 (HLC1, heartbeat and three
 * power topics) and V2 (HLC2, plus six phase topics). They still load, with
 * their connection settings and no topic, and are replaced by V3 on the next
 * save. Their per-signal topics are not carried over: they no longer exist. */
typedef struct {
    char version[4]; /* exactly HLC3 */
    char hb_ms[7];   /* source timeout */
    char wifi_ssid[33], wifi_pass[64];
    char mqtt_uri[128], mqtt_user[64], mqtt_pass[64], mqtt_cid[33];
    char t_energy[96];
} hmi_live_config_t;
#define HMI_LIVE_CONFIG_COMMON_SIZE 397u
#define HMI_LIVE_CONFIG_V1_SIZE 781u
#define HMI_LIVE_CONFIG_V2_SIZE 1357u
/* Copies stored bytes of any record version into the current layout, without
 * validating them. False on any other size or version tag. */
bool hmi_live_config_upgrade(const void *bytes,size_t size,hmi_live_config_t *out);
typedef enum {
    HMI_LIVE_CONFIG_LOADED=0, HMI_LIVE_CONFIG_ABSENT, HMI_LIVE_CONFIG_FAILED
} hmi_live_config_status_t;
typedef enum {
    HMI_LIVE_VALUE_OK=0, HMI_LIVE_VALUE_ABSENT, HMI_LIVE_VALUE_ERROR
} hmi_live_value_status_t;
/* HTR1 is independent of the private HLC3 broker record. A missing selector
 * preserves the existing MQTT commissioning path. Only one driver starts. */
typedef struct {
    char tag[4];
    uint8_t rtu,slave,baud,parity;
} hmi_live_link_t;
hmi_live_config_status_t hmi_live_link_load(const hmi_storage_port_t *port,hmi_live_link_t *out);
hmi_record_outcome_t hmi_live_link_save(const hmi_storage_port_t *port,
    const hmi_live_link_t *expected,const hmi_live_link_t *candidate);
hmi_live_value_status_t hmi_live_link_get(const hmi_live_link_t *link,
    const char *key,char *out,size_t cap);
bool hmi_live_config_wifi_valid(const hmi_live_config_t *value);
bool hmi_live_config_mqtt_valid(const hmi_live_config_t *value);
bool hmi_live_config_sensors_valid(const hmi_live_config_t *value);
bool hmi_live_broker_port_valid(const char *port);
bool hmi_live_broker_uri_build(char *uri, size_t capacity, const char *host, const char *port, bool tls);
bool hmi_live_broker_uri_split(const char *uri, char *host, size_t capacity, char port[6], bool *tls);
/* An individually saved section is staged and never used by the boot loader. */
hmi_live_config_status_t hmi_live_config_load_pending(const hmi_storage_port_t *port,hmi_live_config_t *out);
hmi_record_outcome_t hmi_live_config_save_pending(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate);
bool hmi_live_config_valid(const hmi_live_config_t *value);
hmi_live_value_status_t hmi_live_config_get(const hmi_live_config_t *value,
    const char *key,char *out,size_t cap);
/* Only ABSENT permits legacy commissioning fallback. Output unchanged on failure.
 * The caller serializes access; no automatic repair/erase on corrupted data. */
hmi_live_config_status_t hmi_live_config_load(const hmi_storage_port_t *port,
    hmi_live_config_t *out);
/* expected=NULL means known record absence (legacy or uncommissioned).
 * Save complete normalized candidate, read back and reconcile before reporting.
 * NEW does not activate networking; reboot is required. */
hmi_record_outcome_t hmi_live_config_save(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate);
#ifdef __cplusplus
}
#endif
#endif
