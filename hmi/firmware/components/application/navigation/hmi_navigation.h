#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { HMI_NAV_AUTO=0,HMI_NAV_MANUAL } hmi_nav_mode_t;
typedef struct {
    unsigned page,count,auto_page;
    bool fixed_auto_page;
    hmi_nav_mode_t mode;
    uint32_t auto_interval_ms,manual_timeout_ms,anchor;
} hmi_nav_t;

static inline bool hmi_nav_init(hmi_nav_t *n,unsigned count,uint32_t auto_ms,
                                uint32_t manual_ms,uint32_t now)
{
    if(!n || !count || !auto_ms || !manual_ms ||
       auto_ms>UINT32_MAX/2 || manual_ms>UINT32_MAX/2)return false;
    *n=(hmi_nav_t){.page=0,.count=count,.mode=HMI_NAV_AUTO,
        .auto_interval_ms=auto_ms,.manual_timeout_ms=manual_ms,.anchor=now};
    return true;
}
static inline void hmi_nav_note_input(hmi_nav_t *n,uint32_t now)
{
    n->mode=HMI_NAV_MANUAL;
    n->anchor=now;
}
static inline void hmi_nav_select(hmi_nav_t *n,unsigned page,uint32_t now)
{
    if(page>=n->count)return;
    n->page=page;
    hmi_nav_note_input(n,now);
}

static inline void hmi_nav_set_auto_page(hmi_nav_t *n,unsigned page)
{
    if(page>=n->count)return;
    n->fixed_auto_page=true;
    n->auto_page=page;
    if(n->mode==HMI_NAV_AUTO)n->page=page;
}

static inline void hmi_nav_move(hmi_nav_t *n,int direction,uint32_t now)
{
    if(direction<0)n->page=n->page? n->page-1:n->count-1;
    else if(direction>0)n->page=n->page==n->count-1?0:n->page+1;
    hmi_nav_note_input(n,now);
}
/* LVGL inactivity age is based on input activity, not rendering.
 * Observe only in MANUAL, and never move the anchor backwards.
 */
static inline void hmi_nav_observe_activity(hmi_nav_t *n,uint32_t now,uint32_t idle_ms)
{
    if(n->mode==HMI_NAV_MANUAL && idle_ms<now-n->anchor)
        n->anchor=now-idle_ms;
}
static inline bool hmi_nav_tick(hmi_nav_t *n,uint32_t now)
{
    const uint32_t elapsed=now-n->anchor;
    if(n->mode==HMI_NAV_MANUAL){
        if(elapsed<n->manual_timeout_ms)return false;
        n->mode=HMI_NAV_AUTO;
        if(n->fixed_auto_page)n->page=n->auto_page;
        n->anchor=now;
        return true;
    }
    if(n->fixed_auto_page || elapsed<n->auto_interval_ms)return false;
    n->page=n->page==n->count-1?0:n->page+1;
    n->anchor=now;
    return true;
}
