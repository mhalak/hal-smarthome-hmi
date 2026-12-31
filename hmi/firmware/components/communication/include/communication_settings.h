#ifndef SMARTHOME_COMMUNICATION_SETTINGS_H
#define SMARTHOME_COMMUNICATION_SETTINGS_H

/* Runtime communication settings, read through a key/value getter (NVS on the device).
 *
 * Nothing about the installation is compiled in: transport assignments, slave address,
 * bank base, serial line and topics all come from storage kept outside Git. Anything
 * absent stays "unassigned" and the adapter refuses to start, so a blank board is
 * silent. Keys are at most 15 characters (NVS limit); topics are addressed by the signal
 * index in the production mapping order.
 *
 *   transport  "modbus_rtu" (default) | "mqtt"        hb_ms  heartbeat timeout, default 30000
 *   rtu_slave  1..247   rtu_base  0..65535   rtu_baud  1200..115200 (standard rates)
 *   rtu_par    "none" | "even" | "odd"
 *   rtu_energy_v  "1" (default legacy bank) | "2" (complete 122-word Energy FC16 at base 1000)
 *   rtu_dir    optional base address 0..65535 of the read-only registry directory window (#71); absent = off
 *   rtu_mbox   optional manifest mailbox base 0..65535; absent = off; address alone grants no authority (#22)
 *   t_hb       heartbeat topic     t0..t15  signal topics
 *   t_energy   energy update topic, smarthome.energy.update/1 (#104): replaces t_hb and every tN
 *   Live telemetry (comm_settings_load_live_mqtt) reads t_energy only; t_hb and tN are ignored there.
 *
 * MQTT transport only (network; never in Git, never logged, absent = unassigned):
 *   wifi_ssid  1..32 bytes   wifi_pass  empty-not-allowed: absent = open network, else 8..63
 *   mqtt_uri   mqtt://host[:port] or mqtts://host[:port], no embedded credentials
 *   mqtt_user, mqtt_pass  broker credentials (a password needs a user)
 *   mqtt_prefix  topic prefix of the named operations <prefix>/<entity>/set|read (#70); absent = off
 *   mqtt_cid   client id, 1..32 of [A-Za-z0-9_-]; absent = derived from the MAC by the driver
 */
#include "communication_types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { COMM_TOPIC_MAX = 96 };
typedef enum { COMM_PARITY_UNSET = 0, COMM_PARITY_NONE, COMM_PARITY_EVEN, COMM_PARITY_ODD } comm_parity_t;

typedef enum {
    COMM_KV_OK = 0,      /* value copied to out, NUL terminated */
    COMM_KV_ABSENT,      /* no such key */
    COMM_KV_ERROR        /* present but unreadable (does not fit cap, storage fault) */
} comm_kv_result_t;
typedef comm_kv_result_t (*comm_kv_get_fn)(void *ctx, const char *key, char *out, size_t cap);

enum { COMM_SSID_MAX = 32, COMM_WIFI_PASS_MAX = 63, COMM_URI_MAX = 127, COMM_CRED_MAX = 63, COMM_CLIENT_ID_MAX = 32 };

typedef struct {
    char wifi_ssid[COMM_SSID_MAX + 1];
    char wifi_pass[COMM_WIFI_PASS_MAX + 1];
    char mqtt_uri[COMM_URI_MAX + 1];
    char mqtt_user[COMM_CRED_MAX + 1];
    char mqtt_pass[COMM_CRED_MAX + 1];
    char mqtt_client_id[COMM_CLIENT_ID_MAX + 1];
} comm_network_t;

/* config.mapping points into this struct: keep it where it is after loading. */
typedef struct {
    comm_config_t config;
    comm_mapping_t mapping;
    comm_signal_def_t signals[COMM_MAX_SIGNALS];
    char topics[COMM_MAX_SIGNALS][COMM_TOPIC_MAX];
    char heartbeat_topic[COMM_TOPIC_MAX];
    char energy_topic[COMM_TOPIC_MAX];
    uint32_t rtu_baud;          /* 0 = unassigned */
    comm_parity_t rtu_parity;
    comm_network_t net;         /* parsed for the MQTT transport only */
    int32_t rtu_directory_base; /* read-only registry directory window (#71): -1 = off */
    int32_t rtu_mailbox_base; /* -1 = off; management needs separate injected authority */
    char named_prefix[33];      /* MQTT named operations (#70): empty = off; MQTT transport only */
} comm_settings_t;

/* COMM_OK only when the selected transport is fully assigned and the result passes
 * comm_validate_config. A malformed value is COMM_ERR_SETTING, never coerced. */
comm_error_t comm_settings_load(comm_settings_t *out, comm_kv_get_fn get, void *ctx);
/* Live telemetry: the broker, and at most the one energy update topic (none = no data yet). */
comm_error_t comm_settings_load_live_mqtt(comm_settings_t *out, comm_kv_get_fn get, void *ctx);
/* Explicitly selected live source. No implicit transport or management ingress. */
comm_error_t comm_settings_load_live(comm_settings_t *out, comm_kv_get_fn get, void *ctx);

/* The MQTT transport additionally needs a network assignment (SSID and broker URI):
 * COMM_OK, or COMM_ERR_NETWORK when it is missing. Checked by the driver before any radio use. */
comm_error_t comm_network_validate(const comm_network_t *net);

/* Explicit live variant: telemetry only, with optional broker authentication. */
comm_error_t comm_live_mqtt_validate(const comm_settings_t *settings);

#ifdef __cplusplus
}
#endif
#endif
