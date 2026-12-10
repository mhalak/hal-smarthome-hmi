#ifndef SMARTHOME_COMMUNICATION_GMR_H
#define SMARTHOME_COMMUNICATION_GMR_H

/* Descriptor bootstrap shared by the application and the transport (#54, increment A).
 *
 * The Global Memory Register owns every current value. The communication layer neither
 * registers production names on its own nor keeps a second copy: it binds, by canonical
 * name "<group>.<id>", to entities that exist in the registry. This module is the one place
 * that defines the three legacy energy entities; the Energy dashboard (#51) and the
 * communication service both call comm_gmr_bootstrap_energy(), and a compatible duplicate
 * registration is idempotent, so neither depends on who runs first.
 *
 * Handles: explicit stable slots COMM_GMR_ENERGY_FIRST_HANDLE + signal index (pv_power,
 * grid_power, house_power). That choice is a PROPOSAL pending agreement in #54; no physical
 * Modbus range or MQTT topic is attached to them here.
 */
#include "communication_types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { COMM_GMR_ENERGY_FIRST_HANDLE = 1 };
/* The consumer list of the energy update message (#104): eight fixed slots after the mapping,
 * each "energy.consumer_<k>_name" (TEXT, handle FIRST + 2(k-1)) and "energy.consumer_<k>_power"
 * (F64, W, 0..1000000, the next handle), k = 1..8 in list order. A slot the latest message did not
 * fill is missing; an invalid list makes every slot invalid. */
enum { COMM_GMR_CONSUMER_SLOTS = 8, COMM_GMR_CONSUMER_FIRST_HANDLE = 16 };

/* Canonical GMR name of a mapped signal: "<group>.<id>". False when it does not fit. */
bool comm_gmr_name(const comm_signal_def_t *signal, char *out, size_t capacity);

/* Registers one descriptor per signal of the mapping: numeric signals as F64 (the canonical
 * value is a double), bool as BOOL; plausibility range and TTL from the mapping; readable by
 * every actor, writable only by GMR_TRANSPORT; no Modbus or MQTT mapping. first_handle 0 asks
 * for automatic slots, otherwise handle = first_handle + index. Idempotent. All-or-nothing: the
 * whole group is checked first and nothing is registered if any entity conflicts (the registry
 * cannot roll back). The check and the registration are not one atomic step, so call it from one
 * task (the communication service start, or the application bootstrap before tasks run). */
gmr_result_t comm_gmr_register_mapping(gmr_t *registry, const comm_mapping_t *mapping, gmr_handle_t first_handle);

/* The shared Energy bootstrap: every production mapping signal (handles 1..15) and the eight
 * consumer slots (handles 16..31), all or nothing. */
gmr_result_t comm_gmr_bootstrap_energy(gmr_t *registry);

#ifdef __cplusplus
}
#endif
#endif
