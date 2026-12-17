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
typedef struct {
    gmr_relay_t relay;
    gmr_valve_position_t position;
    double flow_lpm,total_m3,today_m3,month_m3,year_m3;
    uint32_t valid,revision;
    gmr_water_leak_t leak;
    gmr_water_state_t state;
} gmr_water_t;
void gmr_water_store(const gmr_water_t *sample,uint64_t now_ms);
gmr_water_t gmr_water_read(uint64_t now_ms);
#ifdef __cplusplus
}
#endif
