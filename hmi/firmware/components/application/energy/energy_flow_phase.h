#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pulse phase of the Energy flow animation (#115), independent of the callback rate. The phase is
 * in design pixels and advances at ENERGY_FLOW_SPEED_PX_S from the elapsed milliseconds, keeping the
 * fractional remainder, so travel is equal at 10, 20, 25 or 30 Hz. The owner advances it once per
 * animation update and draws every clip and pulse of that update from the same value. A delayed
 * callback advances by the real elapsed travel; missed ticks are not replayed. After a pause longer
 * than ENERGY_FLOW_RESUME_MS (hidden page, stall) the motion resumes from the same phase instead of
 * jumping. Single writer (the LVGL task); the millisecond tick may wrap at 2^32. */
enum { ENERGY_FLOW_SPEED_PX_S=50, ENERGY_FLOW_RESUME_MS=2000 };
typedef struct {
    bool started;
    uint32_t last_ms;
    uint32_t phase;
    uint32_t remainder;     /* px * 1000 not yet a whole pixel */
} energy_flow_phase_t;

static inline uint32_t energy_flow_phase_advance(energy_flow_phase_t *s,uint32_t now_ms)
{
    if(!s)return 0;
    if(!s->started){
        s->started=true;
        s->last_ms=now_ms;
        return s->phase;
    }
    const uint32_t elapsed=now_ms-s->last_ms;
    s->last_ms=now_ms;
    if(elapsed>ENERGY_FLOW_RESUME_MS)return s->phase;
    const uint32_t acc=s->remainder+elapsed*ENERGY_FLOW_SPEED_PX_S;
    s->phase+=acc/1000u;
    s->remainder=acc%1000u;
    return s->phase;
}
