#ifndef SMARTHOME_ENERGY_CONSUMER_H
#define SMARTHOME_ENERGY_CONSUMER_H

/* Pure evaluator of decoded v1 snapshots. No transport, UI, clock reads
 * or hardware side effects. Timestamps are UTC epoch seconds, including
 * fractional seconds. A decoder must validate types before populating
 * this structure (invalid numbers/timestamps become NAN).
 */
#include <stdbool.h>
#include <math.h>

typedef enum {
    ENERGY_NO_SNAPSHOT = 0, ENERGY_V1, ENERGY_UNSUPPORTED
} energy_snapshot_kind_t;
typedef enum {
    ENERGY_ABSENT = 0, ENERGY_GOOD, ENERGY_UNAVAILABLE, ENERGY_BAD
} energy_quality_t;
typedef enum {
    ENERGY_MISSING = 0, ENERGY_VALID, ENERGY_STALE, ENERGY_INVALID
} energy_state_t;
typedef enum {
    ENERGY_SOURCE_NONE = 0, ENERGY_SOURCE_MEASURED, ENERGY_SOURCE_DERIVED
} energy_source_t;
typedef enum {
    ENERGY_FLOW_UNKNOWN = 0, ENERGY_FLOW_IMPORT, ENERGY_FLOW_EXPORT, ENERGY_FLOW_ZERO
} energy_flow_t;

typedef struct {
    energy_quality_t quality;
    double watts;
    double sampled_at;
    bool unit_watts;
} energy_measurement_t;

typedef struct {
    energy_snapshot_kind_t kind;
    energy_measurement_t pv, grid, house;
} energy_snapshot_t;

typedef struct {
    double now, stale_after_s, max_skew_s;
    bool battery_absent;
    /* Set true only when the producer's common AC boundary is verified. */
    bool same_ac_boundary;
} energy_config_t;

typedef struct {
    energy_state_t state;
    double watts; /* NAN unless valid; never use as zero fallback. */
} energy_reading_t;

typedef struct {
    energy_reading_t pv, grid, house;
    energy_source_t house_source;
    energy_flow_t grid_flow;
} energy_result_t;

static inline energy_reading_t energy_unavailable(energy_state_t state)
{
    return (energy_reading_t){.state=state,.watts=NAN};
}

static inline energy_reading_t energy_read(energy_measurement_t m,
                                           energy_config_t c,
                                           bool signed_power)
{
    if (m.quality == ENERGY_ABSENT || m.quality == ENERGY_UNAVAILABLE)
        return energy_unavailable(ENERGY_MISSING);
    if (m.quality != ENERGY_GOOD || !m.unit_watts ||
        !isfinite(m.watts) || fabs(m.watts) > 1000000.0 ||
        (!signed_power && m.watts < 0.0) || !isfinite(m.sampled_at))
        return energy_unavailable(ENERGY_INVALID);

    const double age = c.now - m.sampled_at;
    if (!isfinite(age) || age < -c.max_skew_s)
        return energy_unavailable(ENERGY_INVALID);
    if (age > c.stale_after_s)
        return energy_unavailable(ENERGY_STALE);
    return (energy_reading_t){.state=ENERGY_VALID,.watts=m.watts};
}

static inline energy_result_t energy_evaluate(energy_snapshot_t s,
                                               energy_config_t c)
{
    energy_result_t r = {
        .pv=energy_unavailable(ENERGY_MISSING),
        .grid=energy_unavailable(ENERGY_MISSING),
        .house=energy_unavailable(ENERGY_MISSING),
        .house_source=ENERGY_SOURCE_NONE,
        .grid_flow=ENERGY_FLOW_UNKNOWN
    };
    if (s.kind == ENERGY_NO_SNAPSHOT)
        return r;
    if (s.kind != ENERGY_V1 || !isfinite(c.now) ||
        !isfinite(c.stale_after_s) || c.stale_after_s < 0.0 ||
        !isfinite(c.max_skew_s) || c.max_skew_s < 0.0) {
        r.pv = r.grid = r.house = energy_unavailable(ENERGY_INVALID);
        return r;
    }
    r.pv = energy_read(s.pv,c,false);
    r.grid = energy_read(s.grid,c,true);
    r.house = energy_read(s.house,c,false);

    if (r.house.state == ENERGY_VALID) {
        r.house_source = ENERGY_SOURCE_MEASURED;
    } else if (r.house.state == ENERGY_MISSING && c.battery_absent &&
               c.same_ac_boundary && r.pv.state == ENERGY_VALID &&
               r.grid.state == ENERGY_VALID &&
               fabs(s.pv.sampled_at-s.grid.sampled_at) <= c.max_skew_s) {
        const double derived = r.pv.watts + r.grid.watts;
        if (derived < 0.0) {
            r.house = energy_unavailable(ENERGY_INVALID);
        } else {
            r.house = (energy_reading_t){.state=ENERGY_VALID,.watts=derived};
            r.house_source = ENERGY_SOURCE_DERIVED;
        }
    }
    if (r.grid.state == ENERGY_VALID) {
        r.grid_flow = r.grid.watts > 0.0 ? ENERGY_FLOW_IMPORT :
                      r.grid.watts < 0.0 ? ENERGY_FLOW_EXPORT : ENERGY_FLOW_ZERO;
    }
    return r;
}
#endif
