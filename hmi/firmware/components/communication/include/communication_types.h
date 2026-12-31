#ifndef SMARTHOME_COMMUNICATION_TYPES_H
#define SMARTHOME_COMMUNICATION_TYPES_H

/* Plain-C types shared by the C++ CommunicationAdapter and its C bridge.
 *
 * View and domain code sees only comm_live_data_t: no topics, register
 * addresses or transport dependencies leak through it. Nothing here can
 * command equipment; the adapter only ingests telemetry.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gmr.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { COMM_MAX_SIGNALS = 16, COMM_BANK_HEADER_REGS = 3, COMM_MAX_BANK_REGS = 64,
       COMM_MAPPING_VERSION = 1 };

typedef enum { COMM_TRANSPORT_MODBUS_RTU = 0, COMM_TRANSPORT_MQTT = 1 } comm_transport_t;
typedef enum { COMM_SIGNAL_S16 = 0, COMM_SIGNAL_U16, COMM_SIGNAL_S32, COMM_SIGNAL_U32,
               COMM_SIGNAL_BOOL } comm_signal_type_t;
typedef enum { COMM_WORD_HIGH_FIRST = 0, COMM_WORD_LOW_FIRST } comm_word_order_t;
/* A value is only ever used when the state is COMM_STATE_VALID; zero is a valid value. */
typedef enum { COMM_STATE_MISSING = 0, COMM_STATE_VALID, COMM_STATE_STALE,
               COMM_STATE_INVALID } comm_signal_state_t;
typedef enum { COMM_SOURCE_NO_DATA = 0, COMM_SOURCE_ALIVE, COMM_SOURCE_LOST } comm_source_state_t;

typedef enum {
    COMM_OK = 0, COMM_ERR_NO_MAPPING, COMM_ERR_MAPPING_VERSION, COMM_ERR_UNASSIGNED_MQTT,
    COMM_ERR_UNASSIGNED_RTU, COMM_ERR_SIGNAL_COUNT, COMM_ERR_SIGNAL_ID, COMM_ERR_DUPLICATE_ID,
    COMM_ERR_DECIMALS, COMM_ERR_RANGE, COMM_ERR_LAYOUT, COMM_ERR_VALIDITY_BIT,
    COMM_ERR_HEARTBEAT_TIMEOUT, COMM_ERR_TRANSPORT_NAME, COMM_ERR_TRANSPORT,
    COMM_ERR_SETTING,   /* a stored setting is malformed (never coerced) */
    COMM_ERR_DISABLED,  /* the communication service is not compiled in / enabled */
    COMM_ERR_DRIVER,    /* a hardware or OS driver refused to start */
    COMM_ERR_NETWORK,   /* the MQTT transport has no usable Wi-Fi / broker assignment */
    COMM_ERR_GMR        /* no registry, or a mapped entity is missing or incompatible in it */
} comm_error_t;

/* One entry of the versioned signal mapping. NULL/negative transport fields mean
 * "not assigned": the adapter refuses to start that transport on them. */
typedef struct {
    const char *id;           /* canonical, transport independent, e.g. "grid_power" */
    const char *group;        /* domain: "energy", "water", ... */
    comm_signal_type_t type;
    uint8_t decimals;         /* canonical value = raw / 10^decimals */
    double min, max;          /* inclusive plausibility range of the canonical value */
    const char *mqtt_topic;   /* NULL = unassigned */
    uint8_t reg_offset;       /* first register, relative to the bank base */
    comm_word_order_t word_order; /* 32-bit types only */
    uint8_t validity_bit;     /* bit in the bank's validity register; 0..15 */
    uint32_t max_age_ms;      /* 0 = freshness is governed by the source heartbeat only */
} comm_signal_def_t;

typedef struct {
    uint16_t version;         /* COMM_MAPPING_VERSION */
    const char *name;
    const char *mqtt_heartbeat_topic; /* NULL = unassigned */
    int32_t rtu_bank_base;    /* absolute address of register 0; < 0 = unassigned */
    uint8_t rtu_slave_address;/* 1..247; 0 = unassigned */
    uint8_t rtu_commit_offset;/* last register of the bank; > COMM_BANK_HEADER_REGS */
    uint8_t signal_count;
    const comm_signal_def_t *signals;
    /* One MQTT topic carrying every energy value as smarthome.energy.update/1 (#104); NULL =
     * unassigned. It replaces the heartbeat and all signal topics: it never mixes with them. */
    const char *mqtt_energy_topic;
} comm_mapping_t;

typedef struct {
    comm_transport_t transport;       /* exactly one active transport */
    const comm_mapping_t *mapping;
    uint32_t heartbeat_timeout_ms;    /* 1000..600000 */
    gmr_t *registry;                  /* the Global Memory Register that owns the values; required */
} comm_config_t;

typedef struct {
    const char *id;
    const char *group;
    comm_signal_type_t type;
    comm_signal_state_t state;
    double value;                     /* NaN unless state == COMM_STATE_VALID */
    uint64_t updated_ms;              /* receive time (monotonic ms) of the sample in the registry */
} comm_signal_t;

/* Wall clock for the header and chart only. It never grants command authority.
 * A small negative correction pauses the clock until the new reading catches up. */
typedef struct {
    uint64_t received_ms;
    int64_t utc_ms;
    uint16_t hold_ms;
} comm_panel_clock_t;

static inline int64_t comm_panel_utc_ms(comm_panel_clock_t clock, uint64_t now_ms)
{
    if (clock.utc_ms <= 0 || now_ms < clock.received_ms) return 0;
    uint64_t elapsed = now_ms - clock.received_ms;
    if (elapsed < clock.hold_ms) elapsed = clock.hold_ms;
    if (elapsed > (uint64_t)(INT64_MAX - clock.utc_ms)) return 0;
    return clock.utc_ms + (int64_t)elapsed;
}

typedef struct {
    uint16_t mapping_version;
    uint32_t generation;              /* the registry's value generation (low 32 bits) */
    comm_source_state_t source;
    uint8_t count;
    comm_signal_t signals[COMM_MAX_SIGNALS];
    comm_panel_clock_t panel_clock;
} comm_live_data_t;

typedef struct {
    comm_transport_t transport;
    bool running;
    bool rtu_initialized, mqtt_initialized; /* only the selected transport is ever initialized */
    bool connected;                   /* MQTT session state; RTU: true once a frame was accepted */
    bool wifi_ready;                  /* ESP station has an IP address; false on loss */
    int32_t wifi_rssi;                /* station signal in dBm, zero if unavailable */
    uint32_t heartbeat_age_ms;        /* UINT32_MAX when no heartbeat was seen */
    uint32_t inactive_input_rejected; /* input offered to the transport that is not selected */
    uint32_t updates_accepted, updates_rejected, heartbeats, heartbeat_repeats;
    /* Modbus RTU */
    uint32_t rtu_frames_ok, rtu_crc_errors, rtu_bad_frames, rtu_other_slave, rtu_exceptions;
    uint32_t rtu_incoherent_commits, rtu_duplicate_commits, rtu_old_sequences;
    /* Registry-mapped operations (FC03/FC04/FC06/FC16 outside the legacy bank) */
    uint32_t rtu_mapped_reads, rtu_mapped_writes;
    uint32_t rtu_directory_reads;     /* answered reads of the read-only registry directory window (#71) */
    uint32_t rtu_directory_layout_fault; /* 1 while the window overlaps a registry-mapped value: the window is closed (exception 4) */
    uint32_t rtu_directory_faults;    /* requests refused because of that fault */
    uint32_t rtu_mailbox_requests;    /* accepted-shape requests written to the RTU manifest mailbox (#22): answered by a reply, not an exception */
    uint32_t rtu_mailbox_reply_reads; /* reads of the mailbox reply window that were served */
    uint32_t rtu_mailbox_denied;      /* mailbox accesses refused with exception 2 (wrong shape, request area read, reply not for the reader) */
    uint32_t rtu_mailbox_layout_fault;/* 1 while the mailbox span overlaps a registry-mapped value: the span is closed */
    uint32_t rtu_mailbox_faults;      /* requests refused because of that fault */
    uint32_t rtu_access_denied;       /* unmapped, partial, not readable/writable, or a legacy-fed entity: exception 2 */
    uint32_t rtu_write_rejected;      /* value not exactly representable or out of range: exception 3 */
    uint32_t rtu_unavailable;         /* read of a value that is not valid, or cannot be encoded: exception 4 */
    uint32_t rtu_revision_conflicts;    /* the directory changed under the operation: exception 6 */
    uint32_t rtu_source_not_alive;      /* mapped writes refused: no heartbeat in the current session (exception 6) */
    /* MQTT */
    uint32_t mqtt_messages, mqtt_retained_ignored, mqtt_unknown_topic, mqtt_bad_payload;
    /* Named operations (<prefix>/<entity>/set|read), proposal v1 */
    uint32_t mqtt_named_requests, mqtt_named_ok, mqtt_named_errors, mqtt_named_retained, mqtt_named_malformed, mqtt_named_replays;
    uint32_t mqtt_dropped_disconnected; /* messages delivered while no session is up */
    /* MQTT driver session (filled by the ESP-IDF service, zero otherwise) */
    /* Registry writes by this adapter: batches refused by the registry never change a value. */
    uint32_t gmr_write_failures;
    int32_t gmr_last_result;          /* gmr_result_t of the last refused write, 0 = none */
    uint32_t mqtt_sessions, mqtt_oversized, mqtt_malformed_fragments, mqtt_aborted_messages, mqtt_subscribe_failed;
    uint64_t wifi_loss_ms, mqtt_loss_ms;
    uint32_t radio_restarts;
    uint8_t wifi_channel, wifi_reason, join_reason;
} comm_diagnostics_t;

/* The configured RTU address spans the transport owns (#71, #22): the legacy bank, the registry directory window and the
 * manifest mailbox.
 * `first` is the absolute address of the first register, `words` the whole configured extent INCLUDING unused
 * capacity, so the span is [first, first + words - 1]. */
typedef enum { COMM_SPAN_RTU_LEGACY_BANK = 1, COMM_SPAN_RTU_DIRECTORY = 2, COMM_SPAN_RTU_MANIFEST_MAILBOX = 3 } comm_span_kind_t;
typedef struct {
    comm_span_kind_t kind;
    uint32_t first;
    uint32_t words;
} comm_span_t;

/* Parses "modbus_rtu" / "mqtt". Anything else (including NULL) is COMM_ERR_TRANSPORT_NAME,
 * never a silent default. */
comm_error_t comm_parse_transport(const char *name, comm_transport_t *out);
const char *comm_error_name(comm_error_t error);
/* The same validation the adapter performs at start, without starting anything. */
comm_error_t comm_validate_config(const comm_config_t *config);
/* Built-in production mapping proposal. Every transport field is unassigned (see
 * hmi/docs/architecture/communication-adapter.md), so starting it fails safely. */
const comm_mapping_t *comm_production_mapping(void);

/* One outbound MQTT message produced by a named operation. The adapter holds at most one; the driver
 * takes it right after the input call and publishes it (QoS 0, never retained). */
enum { COMM_MQTT_REPLY_TOPIC_MAX = 96, COMM_MQTT_REPLY_PAYLOAD_MAX = 64 };
typedef struct {
    char topic[COMM_MQTT_REPLY_TOPIC_MAX];
    char payload[COMM_MQTT_REPLY_PAYLOAD_MAX];
    uint16_t length;
} comm_mqtt_reply_t;

#ifdef __cplusplus
}
#endif
#endif
