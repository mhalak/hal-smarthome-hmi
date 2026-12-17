#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* One coherent, read-only snapshot. A clear validity bit is never zero consumption. */
enum { GMR_WATER_FLOW=1, GMR_WATER_TOTAL=2, GMR_WATER_DAY=4, GMR_WATER_MONTH=8, GMR_WATER_YEAR=16 };
typedef enum { GMR_WATER_UNKNOWN, GMR_WATER_DRY, GMR_WATER_WET } gmr_water_leak_t;
typedef enum { GMR_WATER_WAITING, GMR_WATER_LIVE, GMR_WATER_STALE, GMR_WATER_INVALID } gmr_water_state_t;
typedef enum { GMR_RELAY_UNKNOWN, GMR_RELAY_OFF, GMR_RELAY_ON } gmr_relay_t;
typedef enum { GMR_VALVE_UNKNOWN, GMR_VALVE_OPEN, GMR_VALVE_CLOSED } gmr_valve_position_t;
enum { GMR_FILTER_VOLUME=1, GMR_FILTER_AGE=2, GMR_FILTER_LITRES=4, GMR_FILTER_DAYS=8,
       GMR_FILTER_CAPACITY=16, GMR_FILTER_LIFETIME=32, GMR_FILTER_PRICE=64 };
typedef struct {
    double volume_pct,age_pct; /* consumed service life, may exceed 100 */
    double volume_l;
    uint32_t age_days,capacity_l,lifetime_days,price_cents;
    char model[16],due_date[11]; /* empty if unavailable */
    uint8_t enabled,valid;     /* enabled covers percentages only, valid covers numeric fields */
} gmr_water_filter_t;
enum {
    GMR_SOFT_SALT=1, GMR_SOFT_AVAILABLE=2, GMR_SOFT_FLOW=4, GMR_SOFT_DAYS=8,
    GMR_SOFT_PROGRESS=16, GMR_SOFT_ADDED=32, GMR_SOFT_REFILL=64
};
typedef enum { GMR_SOFT_UNKNOWN, GMR_SOFT_OFF, GMR_SOFT_ON } gmr_soft_flag_t;
typedef struct {
    double salt_pct, available_l, flow_lpm, regen_days, regen_pct, added_kg, refill_days;
    gmr_soft_flag_t enabled, holiday;
    uint8_t valid;
} gmr_softener_t;
typedef struct {
    gmr_relay_t relay;
    gmr_valve_position_t position;
    double flow_lpm,total_m3,today_m3,month_m3,year_m3;
    uint32_t valid,revision;
    gmr_water_leak_t leak;
    gmr_water_state_t state;
    gmr_water_filter_t filters[3];
    gmr_softener_t softener;
} gmr_water_t;
void gmr_water_store(const gmr_water_t *sample,uint64_t now_ms);
gmr_water_t gmr_water_read(uint64_t now_ms);
#ifdef __cplusplus
}
#endif
