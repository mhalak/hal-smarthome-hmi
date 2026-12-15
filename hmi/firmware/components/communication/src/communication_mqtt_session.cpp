#include "communication_mqtt_session.h"

#include "communication_water.h"
#include <stdio.h>
#include <string.h>

namespace {

const char kInvalidPayload[] = "!";   /* never parses as a number: the signal becomes invalid */

void drop_assembly(comm_mqtt_session_t *s)
{
    s->assembling = false;
    s->received = 0;
    s->total = 0;
}

void reset_subscriptions(comm_mqtt_session_t *s)
{
    for (int i = 0; i < COMM_MQTT_MAX_TOPICS; i++) {
        s->sub_id[i] = -1;
        s->sub_done[i] = false;
    }
    s->sub_acked = 0;
    s->sub_failed = false;
}

void fail_subscription(comm_mqtt_session_t *s)
{
    if (!s->sub_failed) s->stats.subscribe_failed++;
    s->sub_failed = true;
}

}  // namespace

extern "C" {

void comm_mqtt_session_init(comm_mqtt_session_t *s, const comm_mapping_t *mapping, const char *named_prefix)
{
    comm_mqtt_session_init_manifest(s, mapping, named_prefix, false);
}
void comm_mqtt_session_init_manifest(comm_mqtt_session_t *s, const comm_mapping_t *mapping, const char *named_prefix, bool enabled)
{
    memset(s, 0, sizeof *s);
    reset_subscriptions(s);
    if (!mapping) return;
    if (mapping->mqtt_energy_topic) s->topics[s->topic_count++] = s->energy_topic = mapping->mqtt_energy_topic;
    if (mapping->mqtt_heartbeat_topic) s->topics[s->topic_count++] = mapping->mqtt_heartbeat_topic;
    for (int i = 0; i < mapping->signal_count && s->topic_count < COMM_MQTT_MAX_TOPICS; i++)
        if (mapping->signals[i].mqtt_topic) s->topics[s->topic_count++] = mapping->signals[i].mqtt_topic;
    if (named_prefix && named_prefix[0] && s->topic_count + (enabled ? 8 : 4) <= COMM_MQTT_MAX_TOPICS) {
        static const char *const kLeaf[8] = {"+/set", "+/read", "_dir/page", "_dir/field",
            "_mgmt/manifest/begin", "_mgmt/manifest/chunk", "_mgmt/manifest/commit", "_mgmt/manifest/abort"};
        s->manifest_enabled = enabled;
        for (int k = 0; k < (enabled ? 8 : 4); k++) {
            const int n = snprintf(s->named_topics[k], sizeof s->named_topics[k], "%s/%s", named_prefix, kLeaf[k]);
            if (n > 0 && (size_t)n < sizeof s->named_topics[k]) s->topics[s->topic_count++] = s->named_topics[k];
        }
    }
}

int comm_mqtt_session_topic_count(const comm_mqtt_session_t *s) { return s->topic_count; }

const char *comm_mqtt_session_topic(const comm_mqtt_session_t *s, int index)
{
    return index >= 0 && index < s->topic_count ? s->topics[index] : nullptr;
}

uint32_t comm_mqtt_session_begin(comm_mqtt_session_t *s)
{
    if (s->assembling) s->stats.aborted++;
    drop_assembly(s);
    s->discarding = false;
    reset_subscriptions(s);
    s->active = true;
    s->stats.sessions++;
    return ++s->generation;
}

void comm_mqtt_session_end(comm_mqtt_session_t *s)
{
    if (s->assembling) s->stats.aborted++;
    drop_assembly(s);
    s->discarding = false;
    reset_subscriptions(s);
    s->active = false;
}

bool comm_mqtt_session_active(const comm_mqtt_session_t *s) { return s->active; }
uint32_t comm_mqtt_session_generation(const comm_mqtt_session_t *s) { return s->generation; }
bool comm_mqtt_session_reply_valid(const comm_mqtt_session_t *s, uint32_t generation) { return s->active && s->generation == generation; }

void comm_mqtt_session_subscribe_sent(comm_mqtt_session_t *s, int index, int32_t msg_id)
{
    if (!s->active || index < 0 || index >= s->topic_count) return;
    if (msg_id < 0) {
        fail_subscription(s);
        return;
    }
    s->sub_id[index] = msg_id;
}

comm_mqtt_sub_state_t comm_mqtt_session_on_suback(comm_mqtt_session_t *s, int32_t msg_id, bool granted)
{
    if (s->active && msg_id >= 0) {
        for (int i = 0; i < s->topic_count; i++) {
            if (s->sub_id[i] != msg_id) continue;
            if (!granted) {
                fail_subscription(s);
            } else if (!s->sub_done[i]) {
                s->sub_done[i] = true;
                s->sub_acked++;
            }
            break;
        }
    }
    return comm_mqtt_session_sub_state(s);
}

comm_mqtt_sub_state_t comm_mqtt_session_sub_state(const comm_mqtt_session_t *s)
{
    if (!s->active) return COMM_MQTT_SUB_PENDING;
    if (s->sub_failed) return COMM_MQTT_SUB_FAILED;
    if (s->topic_count > 0 && s->sub_acked == s->topic_count) return COMM_MQTT_SUB_READY;
    return COMM_MQTT_SUB_PENDING;
}

comm_mqtt_frag_result_t comm_mqtt_session_fragment(comm_mqtt_session_t *s, const char *topic, size_t topic_len,
                                                   const uint8_t *data, size_t length, size_t offset, size_t total,
                                                   bool retained, comm_mqtt_message_t *out)
{
    if (!s->active) {
        s->stats.dropped_no_session++;
        return COMM_MQTT_FRAG_DROPPED;
    }
    s->stats.fragments++;

    if (topic) {                                            /* first fragment of a message */
        if (s->assembling) s->stats.aborted++;
        drop_assembly(s);
        s->discarding = false;
        if (offset != 0 || length > total || (length > 0 && !data)) {
            s->stats.malformed++;
            s->discarding = true;                           /* the rest of it, if any, is junk too */
            return COMM_MQTT_FRAG_DROPPED;
        }
        s->topic_ok = topic_len > 0 && topic_len < COMM_TOPIC_MAX;
        if (s->topic_ok) {
            memcpy(s->topic, topic, topic_len);
            s->topic[topic_len] = 0;
        }
        s->retained = retained;
        s->total = total;
        s->received = 0;
        size_t limit = COMM_MQTT_MAX_PAYLOAD;
#if HMI_WATER_LIVE
        if(s->topic_ok && !strcmp(s->topic,WATER_TOPIC))limit=COMM_MQTT_ENERGY_PAYLOAD;
#endif
        if (s->energy_topic && s->topic_ok && !strcmp(s->topic, s->energy_topic)) limit = COMM_MQTT_ENERGY_PAYLOAD;
        if (s->manifest_enabled && s->topic_ok) {
            for (int k = 4; k < 8; ++k)
                if (!strcmp(s->topic, s->named_topics[k])) limit = COMM_MQTT_MANIFEST_PAYLOAD;
        }
        s->oversize = total > limit;
        s->assembling = true;
    } else {
        if (s->discarding) return COMM_MQTT_FRAG_DROPPED;    /* until the next first fragment */
        if (!s->assembling) {                               /* continuation of nothing: late data from an earlier session */
            s->stats.malformed++;
            return COMM_MQTT_FRAG_DROPPED;
        }
        if (offset != s->received || total != s->total || length > s->total - s->received || (length > 0 && !data)) {
            s->stats.malformed++;
            s->discarding = true;                           /* swallow the remainder without counting every piece */
            drop_assembly(s);
            return COMM_MQTT_FRAG_DROPPED;
        }
    }

    if (!s->oversize && length > 0) memcpy(s->payload + s->received, data, length);
    s->received += length;
    if (s->received < s->total) return COMM_MQTT_FRAG_NEED_MORE;

    const bool topic_ok = s->topic_ok;
    drop_assembly(s);
    if (!topic_ok) {
        s->stats.malformed++;
        return COMM_MQTT_FRAG_DROPPED;
    }
    out->topic = s->topic;
    out->retained = s->retained;
    if (s->oversize) {
        s->stats.oversized++;
        out->payload = (const uint8_t *)kInvalidPayload;
        out->length = 1;
    } else {
        out->payload = s->payload;
        out->length = total;
    }
    s->stats.messages++;
    return COMM_MQTT_FRAG_MESSAGE;
}

uint32_t comm_mqtt_reconnect_delay_ms(uint32_t attempt)
{
    const uint32_t base = 1000, cap = 30000;
    if (attempt >= 5) return cap;                           /* 1000 << 5 already exceeds the cap */
    const uint32_t delay = base << attempt;
    return delay < cap ? delay : cap;
}

}  // extern "C"
