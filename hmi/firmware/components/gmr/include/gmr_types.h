#ifndef SMARTHOME_GMR_TYPES_H
#define SMARTHOME_GMR_TYPES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Transport-neutral, bounded current-value registry. All strings are owned copies.
 * Handles are 1-based slots. Logical name index = 2*handle-1, value = 2*handle.
 * Physical Modbus word ranges are separate optional metadata, not logical indices.
 * Callers are trusted firmware modules; actor masks are policy, not authentication.
 * The transport must authenticate/authorize its own external clients. */
enum { GMR_NAME_CAP=96,GMR_DISPLAY_CAP=64,GMR_GROUP_CAP=24,GMR_UNIT_CAP=16,
       GMR_TOPIC_CAP=128,GMR_TEXT_CAP=64,GMR_DEFAULT_CAPACITY=128,GMR_MAX_CAPACITY=512 };
typedef uint32_t gmr_handle_t;
typedef enum { GMR_BOOL=1,GMR_I32,GMR_U32,GMR_F32,GMR_F64,GMR_TEXT } gmr_type_t;
typedef enum { GMR_MISSING=0,GMR_VALID,GMR_STALE,GMR_INVALID } gmr_quality_t;
typedef enum { GMR_LOCAL=1,GMR_TRANSPORT=2,GMR_SIMULATOR=4,GMR_SYSTEM=8 } gmr_actor_t;
typedef enum { GMR_EXACT=0,GMR_PREFIX,GMR_SUBSTRING } gmr_match_t;
/* Physical (wire) encoding of a mapped entity, separate from its canonical type. NATIVE keeps
 * the original meaning: the canonical type's own width, no scaling. Otherwise the wire is a
 * 16/32-bit integer and canonical = raw / 10^decimals; a write is exact or rejected. */
typedef enum { GMR_WIRE_NATIVE=0,GMR_WIRE_S16,GMR_WIRE_U16,GMR_WIRE_S32,GMR_WIRE_U32 } gmr_wire_t;
/* Order of the two words of a 32-bit wire value (also native I32/U32/F32). */
typedef enum { GMR_WORDS_HIGH_FIRST=0,GMR_WORDS_LOW_FIRST } gmr_word_order_t;
typedef enum { GMR_ACCESS_READ=1,GMR_ACCESS_WRITE=2 } gmr_access_t;
typedef enum {
    GMR_OK=0,GMR_BAD_ARGUMENT,GMR_NOT_FOUND,GMR_DENIED,GMR_CONFLICT,
    GMR_CAPACITY,GMR_TYPE_MISMATCH,GMR_INVALID_VALUE,GMR_OUT_OF_ORDER,
    GMR_BUFFER_TOO_SMALL
} gmr_result_t;
typedef struct {
    gmr_handle_t handle; /* 0 requests next unused slot; explicit slots are order independent. */
    char name[GMR_NAME_CAP],display_name[GMR_DISPLAY_CAP],group[GMR_GROUP_CAP],
         owner[GMR_GROUP_CAP],unit[GMR_UNIT_CAP],mqtt_topic[GMR_TOPIC_CAP];
    gmr_type_t type;
    uint32_t read_mask,write_mask,max_age_ms; /* age 0: no individual TTL. */
    bool range_enabled;
    double min,max;
    bool modbus_mapped;
    uint16_t modbus_address,modbus_words; /* value words only, 0-based addresses */
    /* Wire encoding of the mapped words. All zero (the default) is the original behavior. Only
     * meaningful, and only allowed non-zero, when modbus_mapped; modbus_words must equal the
     * wire width. decimals 0..6 needs a wire type and a floating canonical type. word_order
     * other than the default needs exactly two words. */
    gmr_wire_t wire_type;
    gmr_word_order_t word_order;
    uint8_t decimals;
} gmr_descriptor_t;
typedef union {
    uint8_t boolean; /* exactly 0 or 1 */
    int32_t i32;uint32_t u32;float f32;double f64;
    char text[GMR_TEXT_CAP];
} gmr_value_t;
typedef struct {
    gmr_type_t type;
    gmr_quality_t quality;
    gmr_value_t value; /* zeroed for all non-valid qualities; inspect quality first */
    uint64_t received_ms; /* monotonic milliseconds, supplied by owner, not UTC */
    bool sample_utc_known;
    int64_t sample_utc_ms; /* real source timestamp only, zero if unknown */
} gmr_sample_t;
typedef struct { gmr_handle_t handle;gmr_sample_t sample; } gmr_update_t;
typedef struct { uint64_t revision,generation;size_t count,capacity; } gmr_versions_t;
typedef struct { bool is_name;char name[GMR_NAME_CAP];gmr_sample_t sample; } gmr_logical_t;
typedef struct gmr_registry gmr_t;

#endif
