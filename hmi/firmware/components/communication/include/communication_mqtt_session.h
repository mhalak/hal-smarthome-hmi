#ifndef SMARTHOME_COMMUNICATION_MQTT_SESSION_H
#define SMARTHOME_COMMUNICATION_MQTT_SESSION_H

/* Session logic for the MQTT driver. Pure and portable: the ESP-IDF client only forwards its
 * events here, and everything that can go wrong with a broker connection is decided and
 * tested in this file, not in the glue.
 *
 *  - Subscription plan: the energy update topic, the heartbeat topic and every assigned signal topic, nothing else.
 *  - Session generation: every (re)connect starts a new session. Acknowledgements, partial
 *    messages and late data that belong to an earlier session are ignored.
 *  - Ready: the session is usable only when every subscription was acknowledged as granted.
 *    One refusal makes the session failed; it is never reported as connected.
 *  - Reassembly: the client delivers large payloads in fragments (topic only on the first).
 *    Buffers are fixed. A payload larger than COMM_MQTT_MAX_PAYLOAD (COMM_MQTT_ENERGY_PAYLOAD on the
 *    energy update topic) is delivered as one
 *    unparsable payload ("!") so the signal becomes invalid instead of silently keeping an
 *    old value. Out-of-order, inconsistent or topic-less fragments are dropped and counted.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "communication_energy_update.h"
#include "communication_settings.h"
#include "communication_types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    COMM_MQTT_MAX_TOPICS = COMM_MAX_SIGNALS + 10,  /* energy + heartbeat + signals + named/directory filters + four manifest requests */
    COMM_MQTT_MAX_PAYLOAD = 64,
    COMM_MQTT_MANIFEST_PAYLOAD = 96,
    COMM_MQTT_ENERGY_PAYLOAD = ENERGY_UPDATE_MAX_PAYLOAD
};

typedef struct {
    uint32_t sessions;            /* sessions begun */
    uint32_t fragments;           /* fragments received while a session was active */
    uint32_t messages;            /* complete messages handed on */
    uint32_t oversized;           /* payloads over the limit (handed on as invalid) */
    uint32_t malformed;           /* fragments dropped: order, size, topic or pointer errors */
    uint32_t aborted;             /* partial messages replaced by a new first fragment or ended with the session */
    uint32_t dropped_no_session;  /* fragments received while no session was active */
    uint32_t subscribe_failed;    /* subscriptions that could not be sent or were refused */
} comm_mqtt_session_stats_t;

typedef struct {
    const char *topic;            /* NUL terminated, valid until the next fragment call */
    const uint8_t *payload;       /* valid until the next fragment call */
    size_t length;
    bool retained;
} comm_mqtt_message_t;

typedef enum { COMM_MQTT_SUB_PENDING = 0, COMM_MQTT_SUB_READY, COMM_MQTT_SUB_FAILED } comm_mqtt_sub_state_t;
typedef enum { COMM_MQTT_FRAG_NEED_MORE = 0, COMM_MQTT_FRAG_MESSAGE, COMM_MQTT_FRAG_DROPPED } comm_mqtt_frag_result_t;

typedef struct {
    const char *topics[COMM_MQTT_MAX_TOPICS];
    int topic_count;

    bool active;
    uint32_t generation;
    int32_t sub_id[COMM_MQTT_MAX_TOPICS];   /* message id of each sent subscription, -1 = not sent */
    bool sub_done[COMM_MQTT_MAX_TOPICS];
    int sub_acked;
    bool sub_failed;

    bool assembling;
    bool discarding;              /* swallow the rest of a broken message without counting each fragment */
    bool topic_ok;
    bool oversize;
    bool retained;
    size_t total, received;
    char named_topics[8][COMM_TOPIC_MAX];     /* exact management requests added only with explicit opt-in */
    char topic[COMM_TOPIC_MAX];
    bool manifest_enabled;
    const char *energy_topic;     /* the mapping's energy update topic, or NULL */
    uint8_t payload[COMM_MQTT_ENERGY_PAYLOAD];

    comm_mqtt_session_stats_t stats;
} comm_mqtt_session_t;

/* Collects the topics to subscribe from the mapping (unassigned ones are skipped). The
 * mapping must outlive the session. */
/* named_prefix (nullable): when set, the plan also holds <prefix>/+/set and <prefix>/+/read (#70) and the two
 * exact directory request topics <prefix>/_dir/page and <prefix>/_dir/field (#71). */
void comm_mqtt_session_init(comm_mqtt_session_t *s, const comm_mapping_t *mapping, const char *named_prefix);
void comm_mqtt_session_init_manifest(comm_mqtt_session_t *s, const comm_mapping_t *mapping, const char *named_prefix, bool enabled);
int comm_mqtt_session_topic_count(const comm_mqtt_session_t *s);
const char *comm_mqtt_session_topic(const comm_mqtt_session_t *s, int index);

/* The broker accepted the connection: starts a new generation and returns it. Anything
 * pending from the previous session is discarded. */
uint32_t comm_mqtt_session_begin(comm_mqtt_session_t *s);
/* The connection ended (or is being torn down). Partial messages are discarded. */
void comm_mqtt_session_end(comm_mqtt_session_t *s);
bool comm_mqtt_session_active(const comm_mqtt_session_t *s);
/* Reply fence (#70): a reply produced while session `generation` was ready may be published only while that same
 * session is still the active one. A session that ended, or any later session, never receives it. */
uint32_t comm_mqtt_session_generation(const comm_mqtt_session_t *s);
bool comm_mqtt_session_reply_valid(const comm_mqtt_session_t *s, uint32_t generation);

/* Records that subscription `index` was sent with this message id; a negative id means the
 * client could not send it, which fails the session. */
void comm_mqtt_session_subscribe_sent(comm_mqtt_session_t *s, int index, int32_t msg_id);
/* Broker acknowledgement. An unknown id (including one from an earlier session) is ignored;
 * granted == false fails the session. Returns the resulting session state. */
comm_mqtt_sub_state_t comm_mqtt_session_on_suback(comm_mqtt_session_t *s, int32_t msg_id, bool granted);
comm_mqtt_sub_state_t comm_mqtt_session_sub_state(const comm_mqtt_session_t *s);

/* One data event from the client. `topic` is non-NULL only on the first fragment, where
 * offset must be 0. Returns MESSAGE when `out` holds a complete message. */
comm_mqtt_frag_result_t comm_mqtt_session_fragment(comm_mqtt_session_t *s, const char *topic, size_t topic_len,
                                                   const uint8_t *data, size_t length, size_t offset, size_t total,
                                                   bool retained, comm_mqtt_message_t *out);

/* Delay before reconnect attempt `attempt` (0 based): 1 s doubling up to 30 s. */
uint32_t comm_mqtt_reconnect_delay_ms(uint32_t attempt);

#ifdef __cplusplus
}
#endif
#endif
