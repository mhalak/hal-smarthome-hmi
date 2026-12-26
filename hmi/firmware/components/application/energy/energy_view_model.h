#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bench design data is hourly (24 points); the live chart shows up to
 * ENERGY_CHART_POINTS points over the selected time base. */
enum { ENERGY_HISTORY_HOURS=24, ENERGY_CHART_POINTS=48 };
/* Chart time base. The zero value is 24 h, so bench data keeps its axis. */
typedef enum { ENERGY_SPAN_24H=0, ENERGY_SPAN_1H, ENERGY_SPAN_6H } energy_history_span_t;
typedef enum {
    ENERGY_DISPLAY_MISSING=0, ENERGY_DISPLAY_VALID,
    ENERGY_DISPLAY_STALE, ENERGY_DISPLAY_INVALID
} energy_display_state_t;
typedef struct { energy_display_state_t state; double watts; } energy_display_reading_t;
typedef enum { ENERGY_DIR_UNKNOWN=0, ENERGY_DIR_IMPORT, ENERGY_DIR_EXPORT,
               ENERGY_DIR_ZERO } energy_grid_direction_t;
typedef struct {
    const char *name;
    energy_display_reading_t power;
} energy_display_consumer_t;
/* One chart point: powers in W; phase L1..L3 current in A. */
typedef struct {
    energy_display_reading_t pv,house,grid;
    energy_display_reading_t phase[3];
} energy_display_hour_t;
/* Number of valid 75 s slots behind each chart mean, at most 24 per point. */
typedef struct { uint8_t house,phase[3]; } energy_chart_weights_t;
/* A non-power quantity (energy in kWh, state of charge in %). */
typedef struct { energy_display_state_t state; double value; } energy_display_quantity_t;
/* Borrowed arrays are consumed synchronously by the LVGL view. History
 * points are equal intervals over history_span in oldest-to-newest order,
 * the last one ending now; missing points remain gaps.
 * No transport IDs, register offsets, or topic names belong here.
 */
typedef struct {
    energy_display_reading_t pv,house,grid;
    const energy_display_consumer_t *consumers;
    size_t consumer_count;
    /* Why a live list is empty: MISSING (none sent), STALE or INVALID. VALID with a list. */
    energy_display_state_t consumers_state;
    const energy_display_hour_t *history;
    const energy_chart_weights_t *history_weights; /* optional, parallel to history */
    size_t history_count;
    energy_history_span_t history_span;   /* axis of the history points */
    bool simulated;
    /* True only when monitored loads are verified non-overlapping subsets
     * of the measured house total, on the same measurement boundary. */
    bool consumer_boundaries_verified;
    /* Optional stationary battery. Hidden unless installed (safe default).
     * Battery power: positive discharge, negative charge. */
    bool battery_installed;
    energy_display_reading_t battery;
    energy_display_quantity_t battery_soc;      /* percent, 0..100 */
    /* Optional per-phase meter readings, L1..L3. The reading's value is in A
     * for current and in W for power (signed: positive import). Missing when
     * the meter or topic is not configured. */
    energy_display_reading_t phase_current[3],phase_power[3];
    /* Footer day counters and tariff import registers in kWh; "--" unless valid. */
    energy_display_quantity_t pv_today,house_today,tariff_high,tariff_low;
    const struct energy_events *events;
    unsigned event_now;
    bool event_utc;
    /* Monotonic time of the source sample, not the last GUI refresh. */
    uint64_t received_ms;
    bool has_sample, expired, delayed;
} energy_display_data_t;

static inline bool energy_quantity_valid(energy_display_quantity_t q)
{
    return q.state==ENERGY_DISPLAY_VALID && isfinite(q.value) &&
           fabs(q.value)<=1000000000.0;
}

static inline bool energy_display_valid(energy_display_reading_t r)
{
    return r.state==ENERGY_DISPLAY_VALID && isfinite(r.watts) &&
           fabs(r.watts)<=2000000.0;
}
static inline void energy_format_power(char *out,size_t len,energy_display_reading_t r)
{
    if (!energy_display_valid(r)) (void)snprintf(out,len,"-- kW");
    else (void)snprintf(out,len,"%.2f kW",r.watts==0.0 ? 0.0 : r.watts/1000.0);
}
static inline energy_grid_direction_t energy_grid_direction(energy_display_reading_t r)
{
    if (!energy_display_valid(r)) return ENERGY_DIR_UNKNOWN;
    return r.watts>0 ? ENERGY_DIR_IMPORT : r.watts<0 ? ENERGY_DIR_EXPORT : ENERGY_DIR_ZERO;
}
static inline int energy_history_limit(const energy_display_data_t *d)
{
    double max=1000;
    if (d->history) {
        size_t n=d->history_count<ENERGY_CHART_POINTS ? d->history_count : (size_t)ENERGY_CHART_POINTS;
        for(size_t i=0;i<n;i++){
            const energy_display_hour_t h=d->history[i];
            const energy_display_reading_t values[]={h.pv,h.house,h.grid};
            for(size_t j=0;j<3;j++)
                if(energy_display_valid(values[j]) && fabs(values[j].watts)>max)
                    max=fabs(values[j].watts);
        }
    }
    return (int)(ceil(max/1000.0)*1000.0);
}

#ifdef __cplusplus
}
#endif
