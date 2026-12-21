#pragma once
#include <stdbool.h>
#include <stdint.h>

/* LVGL thread only. Swallow the entire wake gesture, including release.
 * Ordinary touches also extend the hold while operating the lit panel. */
typedef struct {
    bool consuming, touched;
    uint64_t last_press_ms;
} display_touch_gate_t;

static inline bool display_consume_touch(display_touch_gate_t *gate, bool dark,
                                         bool pressed, uint64_t now)
{
    if (pressed) {
        gate->last_press_ms = now;
        gate->touched = true;
        if (dark) gate->consuming = true;
    }
    const bool consume = gate->consuming;
    if (!pressed) gate->consuming = false;
    return consume;
}

static inline bool display_touch_active(const display_touch_gate_t *gate, uint64_t now)
{
    return gate->touched && now >= gate->last_press_ms && now - gate->last_press_ms < 300000;
}
