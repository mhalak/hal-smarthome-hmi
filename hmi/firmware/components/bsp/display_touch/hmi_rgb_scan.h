#ifndef HMI_RGB_SCAN_H
#define HMI_RGB_SCAN_H

#include <stdint.h>

/* One RGB panel. The VSYNC ISR is the only writer. Telemetry reads
 * individual counters without blocking the ISR or walking the heap. */
typedef struct {
    uint32_t seq,bad,run,longest;
    /* Bound once before display startup. Must never block or log in the ISR. */
    void (*anomaly)(uint32_t seq,unsigned count,unsigned expected);
} hmi_rgb_scan_t;
extern hmi_rgb_scan_t hmi_rgb_scan;

static inline __attribute__((always_inline)) uint32_t hmi_rgb_read(const uint32_t *field)
{
    return __atomic_load_n(field,__ATOMIC_RELAXED);
}

static inline __attribute__((always_inline)) void hmi_rgb_scan_note(unsigned count,unsigned expected)
{
    hmi_rgb_scan_t *s=&hmi_rgb_scan;
    const uint32_t seq=hmi_rgb_read(&s->seq)+1;
    const uint32_t run=seq>2 && count!=expected ? hmi_rgb_read(&s->run)+1 : 0;
    if(run){
        __atomic_store_n(&s->bad,hmi_rgb_read(&s->bad)+1,__ATOMIC_RELAXED);
        if(run>hmi_rgb_read(&s->longest))__atomic_store_n(&s->longest,run,__ATOMIC_RELAXED);
    }
    __atomic_store_n(&s->run,run,__ATOMIC_RELAXED);
    __atomic_store_n(&s->seq,seq,__ATOMIC_RELAXED);
    if(run && s->anomaly)s->anomaly(seq,count,expected);
}
#endif
