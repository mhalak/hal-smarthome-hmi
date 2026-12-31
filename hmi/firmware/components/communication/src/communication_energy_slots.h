#pragma once
/* Both Energy transports publish the complete list with the numeric batch. */
#include "communication_core.h"
#include "communication_energy_update.h"
#include "communication_gmr.h"
#include <stdio.h>
#include <string.h>

namespace smarthome {
namespace detail {

inline bool bind_energy_consumers(Core &core, uint64_t now_ms)
{
    static_assert(2 * (int)COMM_GMR_CONSUMER_SLOTS <= (int)kMaxExtras, "consumer slots fit the extras");
    static_assert((int)COMM_GMR_CONSUMER_SLOTS == (int)ENERGY_UPDATE_MAX_CONSUMERS, "one slot per list entry");
    if (!core.registry()) return false;
    gmr_handle_t handles[2 * COMM_GMR_CONSUMER_SLOTS];
    gmr_type_t types[2 * COMM_GMR_CONSUMER_SLOTS];
    for (int k = 0; k < COMM_GMR_CONSUMER_SLOTS; k++)
        for (int power = 0; power < 2; power++) {
            char name[GMR_NAME_CAP];
            snprintf(name, sizeof name, "energy.consumer_%d_%s", k + 1, power ? "power" : "name");
            const int i = 2 * k + power;
            types[i] = power ? GMR_F64 : GMR_TEXT;
            if (gmr_find(core.registry(), GMR_TRANSPORT, name, &handles[i]) != GMR_OK) return false;
        }
    return core.bind_extras(handles, types, 2 * COMM_GMR_CONSUMER_SLOTS, now_ms);
}

inline void stage_energy_consumers(Core &core, energy_update_state_t state, int count,
                                   const energy_update_consumer_t *items)
{
    /* Slot k holds list entry k; slots past the list are missing, and an invalid list (or a
     * rejected message) makes every slot invalid. Staged into the same batch. */
    const bool listed = state == ENERGY_UPDATE_VALID;
    const gmr_quality_t list_quality = listed ? GMR_MISSING :
        state == ENERGY_UPDATE_INVALID ? GMR_INVALID : GMR_MISSING;
    for (int k = 0; k < COMM_GMR_CONSUMER_SLOTS; k++) {
        if (listed && k < count) {
            const energy_update_consumer_t &c = items[k];
            gmr_value_t name, power;
            memset(&name, 0, sizeof name);
            memset(&power, 0, sizeof power);
            static_assert(sizeof name.text >= sizeof c.name, "GMR must fit the full Energy name and terminator");
            memcpy(name.text, c.name, ENERGY_UPDATE_NAME_MAX);  // the next byte stays zero
            power.f64 = c.power.value;
            const gmr_quality_t q = c.power.state == ENERGY_UPDATE_VALID ? GMR_VALID :
                                    c.power.state == ENERGY_UPDATE_MISSING ? GMR_MISSING : GMR_INVALID;
            core.report_extra((size_t)(2 * k), GMR_VALID, &name);
            core.report_extra((size_t)(2 * k + 1), q, &power);
        } else {
            core.report_extra((size_t)(2 * k), list_quality, nullptr);
            core.report_extra((size_t)(2 * k + 1), list_quality, nullptr);
        }
    }
}

}  // namespace detail
}  // namespace smarthome
