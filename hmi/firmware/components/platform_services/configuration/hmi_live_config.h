#ifndef HMI_LIVE_CONFIG_H
#define HMI_LIVE_CONFIG_H
#include "hmi_record_store.h"
#ifdef __cplusplus
extern "C" {
#endif

/* V2 wire record: fixed-width ASCII fields, all NUL-terminated and zero-filled
 * after the first NUL. No native integers, pointers or platform padding.
 * Contains secrets: never publish, log or copy into the registry.
 * Topics t0..t8 follow the production signal mapping order: PV, grid and house
 * power, then L1..L3 current and L1..L3 power. V2 appends t3..t8 to the V1
 * record (HLC1, the first HMI_LIVE_CONFIG_V1_SIZE bytes); a stored V1 record
 * still loads, with empty phase topics, and is replaced by V2 on the next save. */
typedef struct {
    char version[4]; /* exactly HLC2 */
    char hb_ms[7];
    char wifi_ssid[33], wifi_pass[64];
    char mqtt_uri[128], mqtt_user[64], mqtt_pass[64], mqtt_cid[33];
    char t_hb[96], t0[96], t1[96], t2[96];
    char t3[96], t4[96], t5[96], t6[96], t7[96], t8[96];
} hmi_live_config_t;
#define HMI_LIVE_CONFIG_V1_SIZE 781u
/* Copies stored bytes of either record version into the current layout, without
 * validating them. False on any other size or version tag. */
bool hmi_live_config_upgrade(const void *bytes,size_t size,hmi_live_config_t *out);
typedef enum {
    HMI_LIVE_CONFIG_LOADED=0, HMI_LIVE_CONFIG_ABSENT, HMI_LIVE_CONFIG_FAILED
} hmi_live_config_status_t;
typedef enum {
    HMI_LIVE_VALUE_OK=0, HMI_LIVE_VALUE_ABSENT, HMI_LIVE_VALUE_ERROR
} hmi_live_value_status_t;
bool hmi_live_config_wifi_valid(const hmi_live_config_t *value);
bool hmi_live_config_mqtt_valid(const hmi_live_config_t *value);
bool hmi_live_config_sensors_valid(const hmi_live_config_t *value);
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
