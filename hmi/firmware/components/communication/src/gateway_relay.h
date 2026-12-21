#pragma once
#include "comm_actions.h"
#include "gmr_water.h"
#include <stddef.h>

/* One instance per explicitly bound gateway output. Caller serializes access. */
typedef struct {
    bool subscribed, known, on;
    bool holding, release_pending;
    bool result_ready, live_channel, panel_button, live_button, receipt;
    bool request_only;
    /* Keep a single overlapping sample while MQTT finishes its current poll.
     * Release has a separate slot so it can always cancel an incomplete hold. */
    comm_action_t button, following;
    uint64_t started, last_touch, button_time;
    uint32_t sent_revision;
    comm_action_t command;
    comm_action_state_t state;
    uint64_t deadline;
} gateway_relay_t;

void gateway_disconnect(gateway_relay_t *r);
void gateway_expire(gateway_relay_t *r, uint64_t now);
bool gateway_observe(gateway_relay_t *r, const char *payload, size_t n, bool retained, uint64_t now);
void gateway_water(gateway_relay_t *r, const gmr_water_t *water, bool retained, uint64_t now);
bool gateway_queue(gateway_relay_t *r, const gmr_water_t *water, comm_action_t command, uint64_t now);
const char *gateway_take(gateway_relay_t *r, const gmr_water_t *water, uint64_t now);

#define PANEL_TEST_REQUEST "hmi/water/open/test/request"
#define PANEL_TEST_RESULT "hmi/water/open/test/result"
#define PANEL_LIVE_REQUEST "hmi/water/open/request"
#define PANEL_LIVE_RESULT "hmi/water/open/result"
bool gateway_panel_identity(const char *uri,const char *user,const char *expected);
bool gateway_dev_panel(const char *uri,const char *broker,const char *user,const char *expected);
#define WATER_BUTTON_TOPIC "hmi/water/disarm_button"
bool gateway_button_take(gateway_relay_t *r,const gmr_water_t *water,uint64_t now,
                         const char *id,uint64_t utc_ms,char *frame,size_t size);
void gateway_receipt(gateway_relay_t *r,const char *id,const void *payload,size_t length,
                     bool retained,uint64_t now);
void gateway_button_cancel(gateway_relay_t *r);
static inline bool gateway_completion_queued(const gateway_relay_t *r)
{
    return r->button==COMM_MAIN_VALVE_DISARM || r->following==COMM_MAIN_VALVE_DISARM;
}
