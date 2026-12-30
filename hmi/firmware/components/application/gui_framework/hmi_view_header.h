#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "hmi_wifi_level.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared V3 information-view header (hmi/docs/design/energy_overview_v3.md):
 * 43 px bar with previous/next chevrons, title, AUTO/MANUAL indicator,
 * page icons and settings gear. LVGL thread only. */
enum { HMI_VIEW_HEADER_HEIGHT = 43 };

typedef struct {
    lv_obj_t *wifi, *mqtt, *age, *clock;
    int64_t utc_minute;
    unsigned age_seconds;
    hmi_wifi_level_t level;
} hmi_view_header_connectivity_t;

typedef enum {
    HMI_BADGE_ENERGY, HMI_BADGE_WATER, HMI_BADGE_HEATING, HMI_BADGE_VRF,
    HMI_BADGE_CABINET, HMI_BADGE_DIAGNOSTICS
} hmi_page_badge_t;

typedef struct {
    lv_event_cb_t navigate;      /* user data: the previous/next context */
    void *previous, *next;
    lv_event_cb_t settings;      /* user data: NULL */
    lv_event_cb_t select;        /* user data: page index */
    const char *const *page_names;
    const hmi_page_badge_t *page_icons;
    const uint32_t *page_colors; /* 0xRRGGBB per page; NULL: neutral frame */
    hmi_view_header_connectivity_t *connectivity; /* optional, GUI-owned */
} hmi_view_header_actions_t;

/* Age is separate from network connectivity. Zero is normal, >60 is offline. */
void hmi_view_header_set_age(hmi_view_header_connectivity_t *status,unsigned seconds);
void hmi_view_header_set_clock(hmi_view_header_connectivity_t *status,int64_t utc_ms);
void hmi_view_header_set_connectivity(hmi_view_header_connectivity_t *status, hmi_wifi_level_t level, bool mqtt);

/* Returns the mode label so the caller can show AUTO or MANUAL. */
lv_obj_t *hmi_view_header_create(lv_obj_t *view, const char *title, unsigned page,
                                 unsigned page_count, const hmi_view_header_actions_t *actions);

#ifdef __cplusplus
}
#endif
