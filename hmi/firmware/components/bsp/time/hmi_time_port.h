#ifndef HMI_TIME_PORT_H
#define HMI_TIME_PORT_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    void *context;
    bool (*monotonic_ms)(void *context,uint64_t *out);
    bool (*utc_ms)(void *context,int64_t *out); /* optional */
} hmi_time_port_t;
typedef struct {
    uint64_t monotonic_ms;
    bool utc_known;
    int64_t utc_ms;
} hmi_time_sample_t;
/* Caller provides UTC trust established by a clock-sync owner, never merely
 * a plausible date. On monotonic failure out is unchanged. UTC failure or
 * unknown trust leaves a valid monotonic sample and utc_known=false/utc_ms=0.
 * A local clock reading is not a remote source's sample timestamp. */
bool hmi_time_read(const hmi_time_port_t *port,bool utc_trusted,hmi_time_sample_t *out);
const hmi_time_port_t *hmi_time_esp(void);
#ifdef __cplusplus
}
#endif
#endif
