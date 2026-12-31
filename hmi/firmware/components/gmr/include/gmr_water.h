#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
/* One coherent, read-only snapshot. A clear validity bit is never zero consumption. */
enum { GMR_WATER_FLOW=1, GMR_WATER_TOTAL=2, GMR_WATER_DAY=4, GMR_WATER_MONTH=8, GMR_WATER_YEAR=16 };
typedef enum { GMR_WATER_UNKNOWN, GMR_WATER_DRY, GMR_WATER_WET } gmr_water_leak_t;
typedef enum { GMR_WATER_WAITING, GMR_WATER_LIVE, GMR_WATER_STALE, GMR_WATER_INVALID, GMR_WATER_HELD } gmr_water_state_t;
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
typedef enum { GMR_SOFT_NO_STATUS, GMR_SOFT_ONLINE, GMR_SOFT_OFFLINE, GMR_SOFT_REGENERATING,
               GMR_SOFT_HOLIDAY, GMR_SOFT_FAULT } gmr_soft_status_t;
typedef struct {
    gmr_soft_status_t status;
    double salt_pct, available_l, flow_lpm, regen_days, regen_pct, added_kg, refill_days;
    gmr_soft_flag_t enabled, holiday;
    uint8_t valid;
} gmr_softener_t;
typedef enum { GMR_PROTECTION_UNKNOWN, GMR_PROTECTION_ARMED, GMR_PROTECTION_DISARMED } gmr_protection_t;
typedef enum { GMR_GUARD_UNKNOWN, GMR_GUARD_NO, GMR_GUARD_YES } gmr_guard_flag_t;
typedef struct {
    gmr_guard_flag_t ready,locked,lock_pending,open_pending,open_permitted,hmi_open_permitted;
} gmr_valve_gateway_t;
typedef struct {
    char rows[6][15];
    uint8_t count;
    bool valid;
} gmr_water_history_t;
typedef struct {
    gmr_protection_t protection;
    gmr_valve_gateway_t gateway;
    gmr_water_leak_t group_leak;
    gmr_relay_t relay;
    gmr_valve_position_t position;
    double flow_lpm,total_m3,today_m3,month_m3,year_m3;
    uint32_t valid,revision;
    gmr_water_leak_t leak;
    gmr_water_state_t state;
    uint64_t received_ms;
    gmr_water_filter_t filters[3];
    gmr_softener_t softener;
    /* Local continuity of permission for a manual action. Never taken from the wire. */
    uint32_t manual_session;
    gmr_water_history_t history;
    /* Bit i is set for an independently received section i within its TTL.
     * Zero for whole snapshots. Never supplied by a publisher. */
    uint8_t fresh_sections;
} gmr_water_t;
void gmr_water_store(const gmr_water_t *sample,uint64_t now_ms);
/* Independently refreshed display data. Sections cannot supply command authority. */
typedef enum { GMR_WATER_METER, GMR_WATER_FILTERS, GMR_WATER_SOFTENER,
               GMR_WATER_DETAILS, GMR_WATER_HISTORY, GMR_WATER_SECTIONS } gmr_water_section_t;
enum { GMR_WATER_FRESH_MS=15000, GMR_WATER_SECTION_MS=30000, GMR_WATER_DISPLAY_MS=60000 };
void gmr_water_store_section(gmr_water_section_t section,const gmr_water_t *sample,uint64_t now_ms);
gmr_water_t gmr_water_read(uint64_t now_ms);
/* Loss revokes authority at once. The presentation reader may still show
 * historical consumption, never an old dry indication or relay position. */
void gmr_water_disconnect(void);
/* Display state follows the meter. Fresh auxiliary sections can outlive it. */
gmr_water_t gmr_water_display_read(uint64_t now_ms);
/* The Water publisher owns protection. Relay feedback only describes power. */
static inline bool gmr_water_all_dry(const gmr_water_t *w)
{
    return w->leak==GMR_WATER_DRY && w->group_leak==GMR_WATER_DRY;
}
static inline bool gmr_water_gateway_idle(const gmr_water_t *w)
{
    return w->state==GMR_WATER_LIVE &&
           w->gateway.ready==GMR_GUARD_YES && w->gateway.lock_pending==GMR_GUARD_NO &&
           w->gateway.open_pending==GMR_GUARD_NO;
}
/* Opening belongs exclusively to the protection controller. Neither a dry
 * sensor nor an eligible physical button grants the panel an ON command. */
static inline bool gmr_water_can_stop(const gmr_water_t *w)
{
    return gmr_water_gateway_idle(w) && w->protection==GMR_PROTECTION_DISARMED &&
           w->gateway.locked==GMR_GUARD_NO && w->gateway.open_permitted==GMR_GUARD_NO;
}
static inline bool gmr_water_reset_context(const gmr_water_t *w)
{
    return gmr_water_gateway_idle(w) && w->gateway.locked==GMR_GUARD_YES &&
           gmr_water_all_dry(w) && w->relay==GMR_RELAY_OFF && w->position!=GMR_VALVE_OPEN &&
           (w->valid&GMR_WATER_FLOW) && w->flow_lpm==0;
}
static inline bool gmr_water_physical_ready(const gmr_water_t *w)
{
    return gmr_water_reset_context(w) && w->protection==GMR_PROTECTION_ARMED &&
           w->gateway.open_permitted==GMR_GUARD_YES;
}
/* The panel can request a guarded reset, never a raw ON. The controller
 * independently verifies the gesture and the actual installation. */
static inline bool gmr_water_live_request(const gmr_water_t *w)
{
    return gmr_water_physical_ready(w) && w->gateway.hmi_open_permitted==GMR_GUARD_YES;
}
/* The controller owns the guard created by an intentional manual OFF.
 * A leak lock requires a new DISARM hold, never a manual ON. */
static inline bool gmr_water_manual_on(const gmr_water_t *w)
{
    return gmr_water_reset_context(w) && w->protection==GMR_PROTECTION_DISARMED &&
           w->gateway.open_permitted==GMR_GUARD_NO && w->gateway.hmi_open_permitted==GMR_GUARD_YES;
}
static inline int gmr_water_control_fresh(const gmr_water_t *w,uint64_t now_ms)
{
    return w && w->state==GMR_WATER_LIVE && now_ms>=w->received_ms &&
           now_ms-w->received_ms<GMR_WATER_FRESH_MS;
}
#ifdef __cplusplus
}
#endif
