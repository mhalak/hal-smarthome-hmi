#ifndef SMARTHOME_COMMUNICATION_ENERGY_UPDATE_H
#define SMARTHOME_COMMUNICATION_ENERGY_UPDATE_H

/* Consumer of the live energy update message, smarthome.energy.update/1 (#104).
 *
 * One MQTT message carries every live energy value as one JSON object
 * (hmi/docs/architecture/energy-update-contract.md). This parser is pure: no
 * transport, registry, clock or heap. It must reach the expected result of
 * every fixture in shared/fixtures/energy/update_v1, exactly as the Python
 * reference consumer tools/energy_update.py does. Read-only: nothing here can
 * command equipment.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ENERGY_UPDATE_VERSION = 1,
    ENERGY_UPDATE_MAX_PAYLOAD = 2048,  /* bytes */
    ENERGY_UPDATE_MAX_DEPTH = 8,       /* the message object is level 1 */
    ENERGY_UPDATE_MAX_CONSUMERS = 8,
    ENERGY_UPDATE_NAME_MAX = 20,       /* printable ASCII characters */
    ENERGY_UPDATE_MAX_KEYS = 512       /* object members held at once while parsing */
};

/* Message keys in contract order. */
typedef enum {
    ENERGY_UPDATE_PV_W = 0, ENERGY_UPDATE_GRID_W, ENERGY_UPDATE_HOUSE_W,
    ENERGY_UPDATE_L1_A, ENERGY_UPDATE_L2_A, ENERGY_UPDATE_L3_A,
    ENERGY_UPDATE_L1_W, ENERGY_UPDATE_L2_W, ENERGY_UPDATE_L3_W,
    ENERGY_UPDATE_PV_TODAY_KWH, ENERGY_UPDATE_HOUSE_TODAY_KWH,
    ENERGY_UPDATE_VT_KWH, ENERGY_UPDATE_NT_KWH,
    ENERGY_UPDATE_BATTERY_W, ENERGY_UPDATE_BATTERY_PCT,
    ENERGY_UPDATE_FIELD_COUNT
} energy_update_field_t;

/* Zero is a valid value; missing, invalid and stale never carry one. */
typedef enum {
    ENERGY_UPDATE_MISSING = 0, ENERGY_UPDATE_VALID, ENERGY_UPDATE_INVALID, ENERGY_UPDATE_STALE
} energy_update_state_t;

typedef struct {
    energy_update_state_t state;
    double value;                      /* NaN unless state == ENERGY_UPDATE_VALID */
} energy_update_value_t;

typedef struct {
    char name[ENERGY_UPDATE_NAME_MAX + 1];
    energy_update_value_t power;       /* W */
} energy_update_consumer_t;

typedef struct {
    bool accepted;                     /* false: the whole message was rejected */
    energy_update_value_t fields[ENERGY_UPDATE_FIELD_COUNT];
    energy_update_state_t consumers_state;
    uint8_t consumer_count;            /* entries, only when consumers_state is VALID */
    energy_update_consumer_t consumers[ENERGY_UPDATE_MAX_CONSUMERS];
} energy_update_t;

/* Working memory for one parse, owned by the caller (about 4 KB) so the parser
 * needs no heap and no large stack frame. Contents are internal. */
typedef struct {
    char arena[ENERGY_UPDATE_MAX_PAYLOAD];
    uint16_t key_offset[ENERGY_UPDATE_MAX_KEYS], key_length[ENERGY_UPDATE_MAX_KEYS];
} energy_update_scratch_t;

/* Parses one message payload. Returns true when it is accepted; then each field
 * is valid, missing or invalid on its own. A rejected message leaves every field
 * and the consumer list invalid. Never reads past `size`. */
bool energy_update_parse(const uint8_t *payload, size_t size, energy_update_scratch_t *scratch,
                         energy_update_t *out);
/* Nothing received yet: every field and the consumer list are missing. */
void energy_update_clear(energy_update_t *out);
/* The source timeout passed: every field and the list that are not missing turn stale. */
void energy_update_expire(energy_update_t *u);
/* The message key of a field, e.g. "pv_w"; NULL for an unknown field. */
const char *energy_update_field_key(energy_update_field_t field);

#ifdef __cplusplus
}
#endif
#endif
