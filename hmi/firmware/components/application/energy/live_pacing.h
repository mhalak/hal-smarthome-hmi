#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Retain fractional credit, but never replay draws after a stall. */
typedef struct { uint32_t last_ms, credit; } live_pacing_t;
static inline bool live_due(live_pacing_t *p,uint32_t now)
{
    uint32_t elapsed=now-p->last_ms;
    p->last_ms=now;
    uint64_t ticks=p->credit+(uint64_t)elapsed*45u;
    p->credit=(uint32_t)(ticks%1000u);
    return ticks>=1000u;
}
