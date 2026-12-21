#pragma once
#include "gmr_presence.h"

/* Only a continuous, fresh vacancy can darken the room. Losing the
 * source wakes even an already dark panel. No sleep state is latched. */
static inline bool display_auto_light(gmr_presence_t p, uint64_t now, bool alarm)
{
    return alarm || !p.known || p.occupied || now < p.vacant_since_ms ||
           now - p.vacant_since_ms < 60000;
}
