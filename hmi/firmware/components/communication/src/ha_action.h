#pragma once
#include <stddef.h>
#include "comm_actions.h"
#include "gmr_water.h"

typedef struct {
    char request_topic[64],result_topic[64],id[33];
    uint64_t started,utc_ms;
    bool subscribed;
    unsigned slot; /* 0 regeneration, 1..3 replacement, 4 salt refill */
    comm_action_state_t state;
} ha_action_t;

bool ha_action_topics(ha_action_t *,const char *panel);
void ha_action_disconnect(ha_action_t *);
bool ha_action_ready(ha_action_t *,const gmr_water_t *,uint64_t now);
bool ha_action_queue(ha_action_t *,const gmr_water_t *,uint64_t now,uint64_t utc,const char id[33]);
bool ha_action_take(ha_action_t *,const gmr_water_t *,uint64_t now,char *frame,size_t cap);
void ha_action_result(ha_action_t *,const char *payload,size_t length,bool retained,uint64_t now);

bool ha_log_read(ha_log_t *,const char *,size_t,bool retained,uint64_t now);
bool ha_log_fresh(const ha_log_t *,uint64_t now);
