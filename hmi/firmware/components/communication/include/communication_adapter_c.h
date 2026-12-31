#ifndef SMARTHOME_COMMUNICATION_ADAPTER_C_H
#define SMARTHOME_COMMUNICATION_ADAPTER_C_H

/* C bridge for the existing C / LVGL code. One process-wide adapter instance. */
#include "communication_types.h"

#ifdef __cplusplus
extern "C" {
#endif
comm_error_t comm_adapter_start(const comm_config_t *config, uint64_t now_ms);
comm_error_t comm_adapter_start_live_mqtt(const comm_config_t *config, uint64_t now_ms);
comm_error_t comm_adapter_start_live_rtu(const comm_config_t *config, uint64_t now_ms);
/* Marks everything the adapter wrote stale in the registry, then stops. False if some entity
 * could not be invalidated. */
bool comm_adapter_stop(uint64_t now_ms);
void comm_adapter_tick(uint64_t now_ms);
/* Applies the same periodic tick and returns current heartbeat validity, without copying signals.
 * Call under the same adapter lock as tick and snapshot. False before a heartbeat or after stop. */
bool comm_adapter_source_alive(uint64_t now_ms);
bool comm_adapter_running(void);
void comm_adapter_snapshot(uint64_t now_ms, comm_live_data_t *out);
void comm_adapter_diagnostics(uint64_t now_ms, comm_diagnostics_t *out);
bool comm_adapter_on_mqtt_message(uint64_t now_ms, const char *topic, const uint8_t *payload,
                                  size_t length, bool retained);
void comm_adapter_on_mqtt_connection(uint64_t now_ms, bool connected);
/* MQTT named operations (#70). Set before comm_adapter_start(); null or empty keeps them off. */
comm_error_t comm_adapter_set_named_mqtt_prefix(const char *prefix);
comm_error_t comm_adapter_set_rtu_directory_base(int32_t base);
/* Optional before start. The configured span is checked at start, but without
 * a separately installed authenticated authority the mailbox remains off. */
comm_error_t comm_adapter_set_rtu_manifest_mailbox_base(int32_t base);
/* Explicit isolated hardware-test policy only (#51). Not a real identity.
 * An ordinary ESP build rejects enable=true. A test build still requires the
 * composition owner to opt in before start, after booting durable storage. */
comm_error_t comm_adapter_set_manifest_test_mode(bool enable);
bool comm_adapter_set_manifest_active_revision(uint64_t revision);
typedef struct {
    const uint8_t *data;
    size_t length;
    uint64_t revision;
    uint32_t session,principal,token,fence;
} comm_manifest_job_t;
/* Claim under adapter lock; apply outside it; finish under lock.
 * The job is borrowed from staging and valid only until finish. */
bool comm_adapter_claim_manifest(uint64_t now_ms, comm_manifest_job_t *job);
bool comm_adapter_finish_manifest(uint64_t now_ms, const comm_manifest_job_t *job, int status);
/* Pure query (no adapter, no registry access) of the FULL configured RTU spans, sorted by address: the legacy bank
 * (none while mapping->rtu_bank_base < 0) and the directory window (none while directory_base == -1, otherwise
 * 16 + 105 * registry_capacity words, unused slots included). #53 reserves these before boot and activation.
 * COMM_ERR_LAYOUT: a span runs past 0xFFFF, the bank is malformed, or the spans overlap (*count = 0).
 * COMM_ERR_RANGE: `out` is too small; *count is the required number and nothing is written (out may be NULL when
 * out_capacity is 0). COMM_ERR_SETTING: null count, directory_base outside -1..0xFFFF, or capacity 0 with a window.
 * start() enforces exactly this arithmetic, so a configuration this query accepts has no span conflict. */
comm_error_t comm_rtu_reserved_spans(const comm_mapping_t *mapping, int32_t directory_base, uint32_t registry_capacity,
                                     comm_span_t *out, size_t out_capacity, size_t *count);
/* Same as comm_rtu_reserved_spans plus the manifest mailbox (#22): 83 words at `mailbox_base` (-1 = none, 0..0xFFFF), kind
 * COMM_SPAN_RTU_MANIFEST_MAILBOX, at most three spans, sorted by address. Error codes as above. The v1 query is unchanged
 * and never reports a mailbox. */
comm_error_t comm_rtu_reserved_spans_v2(const comm_mapping_t *mapping, int32_t directory_base, uint32_t registry_capacity,
                                        int32_t mailbox_base, comm_span_t *out, size_t out_capacity, size_t *count);
/* After comm_adapter_on_mqtt_message(): the reply that message produced, if any. */
bool comm_adapter_take_mqtt_reply(comm_mqtt_reply_t *out);
size_t comm_adapter_on_rtu_frame(uint64_t now_ms, const uint8_t *frame, size_t length,
                                 uint8_t *response, size_t response_capacity);
#ifdef __cplusplus
}
#endif
#endif
