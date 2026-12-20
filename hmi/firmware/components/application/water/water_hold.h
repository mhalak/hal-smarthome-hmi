#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Touch progress, independent of LVGL and transport. A pause in actual touch
 * samples cancels the gesture. A timer alone must never finish it. */
typedef struct {
    uint32_t start, last_touch, last_sent;
    bool active, sent;
} water_hold_t;

typedef bool (*water_submit_t)(uint32_t elapsed_ms);

static inline void water_hold_cancel(water_hold_t *h)
{
    *h=(water_hold_t){0};
}

static inline bool water_hold_begin(water_hold_t *h,uint32_t now,water_submit_t submit)
{
    *h=(water_hold_t){.start=now,.last_touch=now,.active=submit && submit(0)};
    return h->active;
}

static inline void water_hold_step(water_hold_t *h,uint32_t now,water_submit_t submit)
{
    if(!h->active)return;
    const uint32_t elapsed=now-h->start;
    if(now-h->last_touch>=400 || elapsed>=5750 || elapsed-h->last_sent>=1000){
        water_hold_cancel(h);
        return;
    }
    h->last_touch=now;
    /* Leave 200 ms for delivery jitter at the five-second threshold. */
    const bool complete=elapsed>=5200;
    if(!complete && (elapsed>=5000 || elapsed-h->last_sent<400))return;
    if(!submit || !submit(elapsed)){
        water_hold_cancel(h);
        return;
    }
    h->last_sent=elapsed;
    h->sent=complete;
    h->active=!complete;
}
