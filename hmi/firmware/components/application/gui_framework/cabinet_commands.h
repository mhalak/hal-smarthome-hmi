#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CAB_RELAY_UNMAPPED, CAB_RELAY_DISABLED, CAB_RELAY_OFFLINE, CAB_RELAY_WAITING,
    CAB_RELAY_READY, CAB_RELAY_PENDING, CAB_RELAY_REJECTED, CAB_RELAY_OBSERVED,
    CAB_RELAY_UNCONFIRMED, CAB_RELAY_PROTECTED, CAB_RELAY_ACCEPTED, CAB_RELAY_REFRESHING
} cab_relay_status_t;

typedef struct {
    cab_relay_status_t status;
    bool known, on, allow_on, allow_off;
    bool cached; /* Last reported bit, never an acknowledgement. */
    uint32_t session; /* Zero for ports without a feedback session. */
} cab_relay_state_t;

/* A separate, trusted controller owns authorization and fresh feedback.
 * All callbacks run on the GUI thread and must return without network waits.
 * watch(NULL,NULL) ends the current interest. submit must recheck the exact
 * ID, address, session, target state and interlocks before accepting a request. */
typedef struct {
    void (*watch)(const char *id,const char *address);
    cab_relay_state_t (*poll)(const char *id,const char *address);
    bool (*submit)(const char *id,const char *address,bool on,uint32_t session);
} cab_relay_port_t;

/* Bind before UI creation. The port must live as long as the application. */
void cabinet_bind_relays(const cab_relay_port_t *port);

static inline bool cab_relay_can_set(cab_relay_state_t s,bool on)
{
    return (s.status==CAB_RELAY_READY || s.status==CAB_RELAY_OBSERVED) &&
           (s.known || s.cached) && s.on!=on && (on?s.allow_on:s.allow_off);
}
