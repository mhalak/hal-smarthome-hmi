#ifndef SMARTHOME_COMMUNICATION_WIRE_H
#define SMARTHOME_COMMUNICATION_WIRE_H

/* Wire codec for registry-mapped Modbus words (#54 B). Pure: no registry, no clock.
 *
 * The GMR descriptor says how an entity's value is laid out on the wire (wire type, word
 * order, decimals); the canonical type and value stay separate. Conversion is exact or it is
 * refused: nothing is rounded, clipped or guessed, and a failed call leaves its output alone.
 *   decode: canonical = raw / 10^decimals, then checked against the type and the descriptor range.
 *   encode: a VALID sample whose value is exactly representable on the wire, in range.
 */
#include "gmr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    COMM_WIRE_OK = 0,
    COMM_WIRE_BAD_ARGUMENT,        /* null, unmapped or unsupported descriptor, wrong sample type, non-valid sample */
    COMM_WIRE_NOT_REPRESENTABLE,   /* not a boolean, not finite, finer than the wire, outside the wire type */
    COMM_WIRE_OUT_OF_RANGE         /* outside the canonical type or the descriptor's plausibility range */
} comm_wire_result_t;

/* `words` holds descriptor->modbus_words registers. On OK the sample is VALID with the
 * descriptor's type; received_ms is left zero for the caller to set. */
comm_wire_result_t comm_wire_decode(const gmr_descriptor_t *descriptor, const uint16_t *words, gmr_sample_t *out);
/* Writes descriptor->modbus_words registers on OK only. */
comm_wire_result_t comm_wire_encode(const gmr_descriptor_t *descriptor, const gmr_sample_t *sample, uint16_t *words);

#ifdef __cplusplus
}
#endif
#endif
