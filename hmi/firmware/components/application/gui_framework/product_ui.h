#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Serialized boot only: register fixed simulation power entities before dynamic inventory. */
bool product_ui_prepare_bench(void);
void product_ui_configure_energy(bool pv,bool grid,bool house);
/* Called once before graphics startup. The mapped slots must outlive the UI. */
bool product_ui_load_cabinet(const uint8_t *data,size_t length);

struct hmi_gmr_config;
/* LVGL thread only; config is borrowed for the GUI lifetime, or NULL when
 * no dynamic inventory is commissioned. */
bool product_ui_create(bool (*monotonic_ms)(uint64_t *),struct hmi_gmr_config *config);

/* Saved energy chart history (#100). Every callback runs on the LVGL thread
 * and must return without waiting for storage or the network. */
typedef enum {
    PRODUCT_HISTORY_PENDING=0,  /* the saved record is still being read */
    PRODUCT_HISTORY_NONE,       /* nothing saved, or storage unavailable */
    PRODUCT_HISTORY_LOADED
} product_history_load_t;
typedef struct {
    void *context;
    /* True only for UTC that a clock-sync owner trusts, never a plausible date. */
    bool (*utc_ms)(void *context,int64_t *out);
    /* The record an earlier run saved, copied into out (cap bytes). */
    product_history_load_t (*load)(void *context,uint8_t *out,size_t cap,size_t *size);
    /* Copies the record; it is written later, off the LVGL thread. */
    void (*save)(void *context,const uint8_t *data,size_t size);
} product_energy_history_port_t;
/* Serialized boot, before product_ui_create. The port is borrowed for the GUI
 * lifetime. Without one the chart history stays in RAM only. */
void product_ui_bind_energy_history(const product_energy_history_port_t *port);

/* Installed once before UI creation. Neither callback may wait for a network reply. */
typedef enum {
    PRODUCT_VALVE_OFFLINE, PRODUCT_VALVE_READY, PRODUCT_VALVE_PENDING,
    PRODUCT_VALVE_REJECTED, PRODUCT_VALVE_OBSERVED, PRODUCT_VALVE_UNKNOWN
} product_valve_state_t;
typedef enum { PRODUCT_VALVE_OFF, PRODUCT_VALVE_ON, PRODUCT_VALVE_DISARM,
               PRODUCT_VALVE_HOLD, PRODUCT_VALVE_RELEASE, PRODUCT_VALVE_OPEN_PRESS } product_valve_command_t;
typedef struct {
    bool (*submit)(product_valve_command_t command);
    product_valve_state_t (*poll)(void);
    bool supports_disarm;
    bool live_request_only;
} product_valve_port_t;
void product_ui_bind_main_valve(const product_valve_port_t *port);

typedef enum {
    PRODUCT_REGEN_BLOCKED, PRODUCT_REGEN_READY, PRODUCT_REGEN_PENDING,
    PRODUCT_REGEN_REQUESTED, PRODUCT_REGEN_REJECTED, PRODUCT_REGEN_UNKNOWN
} product_regen_state_t;
typedef struct {
    bool (*submit)(void);
    product_regen_state_t (*poll)(void);
} product_regen_port_t;
void product_ui_bind_regeneration(const product_regen_port_t *port);

/* Slots 1..3 record filter replacements. Slot 4 records one 20 kg refill. */
typedef struct {
    unsigned mask,count;
    char rows[6][15];
    bool valid;
} product_service_log_t;
typedef struct {
    bool (*submit)(unsigned slot);
    product_regen_state_t (*poll)(unsigned slot,product_service_log_t *history);
} product_service_port_t;
void product_ui_bind_maintenance(const product_service_port_t *port);

/* LVGL-thread-only: explicit interaction enters or extends MANUAL. */
void product_ui_note_input(void);
