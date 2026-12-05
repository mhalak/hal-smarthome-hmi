#include "communication_rtu_framer.h"

#include <string.h>

extern "C" {

void comm_rtu_framer_init(comm_rtu_framer_t *f) { memset(f, 0, sizeof *f); }

void comm_rtu_framer_push(comm_rtu_framer_t *f, const uint8_t *data, size_t length)
{
    if (!data || length == 0) return;
    if (f->bad) return;                                        /* poisoned: wait for the boundary */
    if (length > (size_t)(COMM_RTU_MAX_ADU - f->length)) {
        f->bad = true;                                         /* too long to be a frame: drop it whole */
        f->overflows++;
        return;
    }
    memcpy(f->buf + f->length, data, length);
    f->length = (uint16_t)(f->length + length);
}

void comm_rtu_framer_mark_bad(comm_rtu_framer_t *f) { f->bad = true; }

bool comm_rtu_framer_boundary(comm_rtu_framer_t *f, const uint8_t **frame, size_t *length)
{
    const bool had_data = f->length > 0;
    const bool ok = had_data && !f->bad;
    if (f->bad) f->dropped++;
    if (ok) { *frame = f->buf; *length = f->length; }
    f->length = 0;
    f->bad = false;
    return ok;
}

uint32_t comm_rtu_framer_overflows(const comm_rtu_framer_t *f) { return f->overflows; }
uint32_t comm_rtu_framer_dropped(const comm_rtu_framer_t *f) { return f->dropped; }

}
