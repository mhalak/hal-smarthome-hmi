#pragma once
/* Pure mapping from a decoded energy snapshot to the Energy view model.
 * No LVGL, transport, clock reads or allocation; host-tested against the
 * shared v1 fixtures. The caller supplies `now` (UTC epoch seconds, NAN
 * when the device clock is not synchronized).
 */
#include <stdbool.h>
#include <math.h>
#include "energy_consumer.h"
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Device clock earlier than this is treated as never synchronized. */
#define ENERGY_CLOCK_MIN_VALID_S 1735689600.0 /* 2025-01-01T00:00:00Z */

/* Contract v1 consumer defaults (energy-data-contract.md, decided 2026-12-04).
 * same_ac_boundary stays false until the source mapping verifies it, so house
 * power is never derived on the device yet.
 */
static inline energy_config_t energy_presenter_config(double now)
{
    return (energy_config_t){
        .now=now, .stale_after_s=30.0, .max_skew_s=5.0,
        .battery_absent=true, .same_ac_boundary=false
    };
}

static inline double energy_presenter_clock(double epoch_s)
{
    return isfinite(epoch_s) && epoch_s>=ENERGY_CLOCK_MIN_VALID_S ? epoch_s : NAN;
}

static inline energy_display_reading_t energy_present_reading(energy_reading_t r)
{
    switch(r.state){
    case ENERGY_VALID:
        return (energy_display_reading_t){ENERGY_DISPLAY_VALID,r.watts};
    case ENERGY_STALE:
        return (energy_display_reading_t){ENERGY_DISPLAY_STALE,NAN};
    case ENERGY_INVALID:
        return (energy_display_reading_t){ENERGY_DISPLAY_INVALID,NAN};
    default:
        return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    }
}

/* Evaluate the latest snapshot at `now` and fill the view model. A snapshot
 * that arrives while the clock is unsynchronized cannot be checked for
 * freshness, so every reading is invalid (fail closed). Consumers and
 * history have no live source yet and stay empty.
 */
static inline void energy_present(const energy_snapshot_t *latest,double now,
                                  energy_display_data_t *out)
{
    const energy_snapshot_t none={.kind=ENERGY_NO_SNAPSHOT};
    const energy_result_t r=energy_evaluate(latest ? *latest : none,
                                            energy_presenter_config(now));
    *out=(energy_display_data_t){
        .pv=energy_present_reading(r.pv),
        .house=energy_present_reading(r.house),
        .grid=energy_present_reading(r.grid),
        .consumers=NULL, .consumer_count=0,
        .history=NULL, .history_count=0,
        .simulated=false
    };
}

#ifdef __cplusplus
}
#endif
