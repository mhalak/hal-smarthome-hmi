#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The composition root supplies a non-blocking button input port before UI creation.
 * Zero begins a gesture. A successful submission is not equipment feedback. */
void product_ui_bind_water_button(bool (*submit)(uint32_t elapsed_ms));

/* Serialized boot only: register fixed simulation power entities before dynamic inventory. */
bool product_ui_prepare_bench(void);
void product_ui_configure_energy(bool pv,bool grid,bool house);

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

/* LVGL-thread-only: explicit interaction enters or extends MANUAL. */
void product_ui_note_input(void);
