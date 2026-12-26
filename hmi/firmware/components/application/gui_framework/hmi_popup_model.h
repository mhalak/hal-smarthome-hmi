#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Zero-initialise the config. Unused rows terminate the list. */
enum { HMI_POPUP_MAX_ROWS=10, HMI_POPUP_COMMANDS=3 };
typedef enum { HMI_HOLD_CANCEL, HMI_HOLD_WAIT, HMI_HOLD_READY } hmi_hold_result_t;
typedef enum {
    HMI_POPUP_END, HMI_POPUP_FIELD, HMI_POPUP_SECONDARY, HMI_POPUP_RANGE, HMI_POPUP_NOTE
} hmi_popup_kind_t;

typedef struct {
    hmi_popup_kind_t kind;
    const char *name, *value;
    uint32_t color;       /* RGB, 0 selects the default. Domain owns severity. */
    double percent;       /* RANGE only. NAN for unknown, 0 is a real reading. */
    bool divider;
} hmi_popup_row_t;

typedef struct {
    const char *title, *status;
    uint32_t status_color;
    const char *alert; /* Optional persistent warning beside the status. */
    uint32_t alert_color;
    unsigned name_width;  /* Optional, pixels. */
    const char *disabled_action, *footer_hint;
    struct {
        const char *caption;
        uint32_t color;
        void (*press)(void); /* NULL means disabled. */
        uint32_t hold_ms; /* Zero uses a click, otherwise continuous pointer contact. */
        /* Optional bounded wait at the end of a hold. Never runs on release. */
        hmi_hold_result_t (*hold_check)(unsigned index);
        uint32_t max_wait_ms;
    } commands[HMI_POPUP_COMMANDS];
    hmi_popup_row_t rows[HMI_POPUP_MAX_ROWS];
} hmi_popup_config_t;

static inline size_t hmi_popup_row_count(const hmi_popup_config_t *config)
{
    size_t n=0;
    while(n<HMI_POPUP_MAX_ROWS && config->rows[n].kind!=HMI_POPUP_END)n++;
    return n;
}

/* Clamp the graphical bar only. Negative and non-finite readings have no bar. */
static inline int hmi_popup_bar_value(double percent)
{
    if(!isfinite(percent) || percent<0)return -1;
    return percent>=100?100:(int)percent;
}
