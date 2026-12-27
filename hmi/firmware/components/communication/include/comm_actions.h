#ifndef HMI_COMM_ACTIONS_H
#define HMI_COMM_ACTIONS_H
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { COMM_MAIN_VALVE_ON = 4, COMM_MAIN_VALVE_OFF, COMM_MAIN_VALVE_DISARM,
               COMM_MAIN_VALVE_HOLD = 8, COMM_MAIN_VALVE_RELEASE, COMM_MAIN_VALVE_OPEN_PRESS } comm_action_t;
typedef enum {
    COMM_ACTION_IDLE, COMM_ACTION_QUEUED, COMM_ACTION_SENT, COMM_ACTION_ACCEPTED,
    COMM_ACTION_REJECTED, COMM_ACTION_OBSERVED, COMM_ACTION_TIMEOUT, COMM_ACTION_UNKNOWN
} comm_action_state_t;

typedef struct {
    char request_id[33];
    bool ready; /* Subscriptions granted in this session. */
    comm_action_state_t state;
} comm_action_result_t;

/* A single outstanding intent. Only the main valve at slot 0 is supported.
 * A true result means queued locally. Compare request_id when polling.
 * Unavailable in all standard firmware profiles. */
bool comm_service_action_submit(comm_action_t action, unsigned slot, comm_action_result_t *out);
bool comm_service_action_status(comm_action_result_t *out);
typedef struct {
    uint64_t received;
    unsigned mask,count;
    char rows[6][15];
    bool valid;
} ha_log_t;

#ifdef CONFIG_HMI_HA_REGENERATION
bool comm_service_maintenance_status(unsigned slot,comm_action_result_t *out,ha_log_t *history);
bool comm_service_maintenance_submit(unsigned slot,uint64_t utc_ms);
/* Separate HA request channel. The composition root supplies trusted UTC. */
bool comm_service_regeneration_submit(uint64_t utc_ms);
bool comm_service_regeneration_status(comm_action_result_t *out);
#endif
#ifdef HMI_CABINET_CONTROL
/* Same protected path for a Cabinet hold. Require its original Water session. */
bool comm_service_cabinet_manual(comm_action_t action,uint32_t session,comm_action_result_t *out);
#endif

#ifdef __cplusplus
}
#endif
#endif
