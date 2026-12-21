#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Boot-relative milliseconds. Repeated vacant heartbeats preserve the edge. */
typedef struct {
    bool known, occupied;
    uint64_t received_ms, vacant_since_ms;
} gmr_presence_t;

void gmr_presence_store(bool occupied, uint64_t now_ms);
void gmr_presence_invalidate(void);
gmr_presence_t gmr_presence_read(uint64_t now_ms);
#ifdef __cplusplus
}
#endif
