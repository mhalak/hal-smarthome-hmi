#pragma once
#include <stdbool.h>

/* Only the initial read and the 1 Hz callback own history sampling.
 * Reactivation and unit changes read fresh data without advancing history. */
typedef struct { bool sample,present; } energy_update_t;

static inline energy_update_t energy_update_plan(bool periodic,bool selected,bool on_screen)
{
    return (energy_update_t){periodic,selected&&on_screen};
}
