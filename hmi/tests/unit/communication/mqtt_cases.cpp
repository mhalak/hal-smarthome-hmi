// MQTT driver logic (#50): subscription plan and session state, fragment reassembly,
// session generations, reconnect delay and the network assignment. The ESP-IDF client that
// feeds these functions is compiled by the firmware CI only.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "communication_adapter.h"
#include "communication_mqtt_session.h"
#include "communication_settings.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL mqtt_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static const uint8_t *u8(const char *s) { return (const uint8_t *)s; }

// One whole message delivered in a single fragment.
static comm_mqtt_frag_result_t whole(comm_mqtt_session_t *s, const char *topic, const char *payload, bool retained,
                                     comm_mqtt_message_t *out) {
    const size_t n = std::strlen(payload);
    return comm_mqtt_session_fragment(s, topic, std::strlen(topic), u8(payload), n, 0, n, retained, out);
}

// The same message cut into pieces of `piece` bytes (topic only on the first, as the client does).
static comm_mqtt_frag_result_t pieces(comm_mqtt_session_t *s, const char *topic, const char *payload, size_t piece,
                                      bool retained, comm_mqtt_message_t *out) {
    const size_t n = std::strlen(payload);
    comm_mqtt_frag_result_t r = COMM_MQTT_FRAG_NEED_MORE;
    size_t off = 0;
    do {
        const size_t len = n - off < piece ? n - off : piece;
        r = comm_mqtt_session_fragment(s, off == 0 ? topic : nullptr, off == 0 ? std::strlen(topic) : 0,
                                       u8(payload) + off, len, off, n, retained, out);
        off += len;
    } while (off < n && r == COMM_MQTT_FRAG_NEED_MORE);
    return r;
}

static void ready_session(comm_mqtt_session_t *s, const comm_mapping_t *m) {
    comm_mqtt_session_init(s, m, nullptr);
    comm_mqtt_session_begin(s);
    for (int i = 0; i < comm_mqtt_session_topic_count(s); i++) comm_mqtt_session_subscribe_sent(s, i, 100 + i);
    for (int i = 0; i < comm_mqtt_session_topic_count(s); i++) comm_mqtt_session_on_suback(s, 100 + i, true);
}

static void plan_and_subscriptions(const comm_mapping_t *m) {
    comm_mqtt_session_t s;
    comm_mqtt_session_init(&s, m, nullptr);
    CHECK(comm_mqtt_session_topic_count(&s) == m->signal_count + 1);
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, 0), m->mqtt_heartbeat_topic));          // heartbeat first
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, 1), m->signals[0].mqtt_topic));
    CHECK(comm_mqtt_session_topic(&s, -1) == nullptr && comm_mqtt_session_topic(&s, 99) == nullptr);

    // The unassigned production mapping subscribes to nothing.
    comm_mqtt_session_t blank;
    comm_mqtt_session_init(&blank, comm_production_mapping(), nullptr);
    CHECK(comm_mqtt_session_topic_count(&blank) == 0);

    // Not ready before any session, not ready until every subscription is granted.
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_PENDING && !comm_mqtt_session_active(&s));
    CHECK(comm_mqtt_session_begin(&s) == 1 && comm_mqtt_session_active(&s));
    const int n = comm_mqtt_session_topic_count(&s);
    for (int i = 0; i < n; i++) comm_mqtt_session_subscribe_sent(&s, i, 7 + i);
    for (int i = 0; i < n - 1; i++) CHECK(comm_mqtt_session_on_suback(&s, 7 + i, true) == COMM_MQTT_SUB_PENDING);
    CHECK(comm_mqtt_session_on_suback(&s, 7 + 99, true) == COMM_MQTT_SUB_PENDING);          // unknown id ignored
    CHECK(comm_mqtt_session_on_suback(&s, 7, true) == COMM_MQTT_SUB_PENDING);               // duplicate ack does not count twice
    CHECK(comm_mqtt_session_on_suback(&s, 7 + n - 1, true) == COMM_MQTT_SUB_READY);
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_READY);

    // A refusal fails the session for good, even if the rest are granted afterwards.
    comm_mqtt_session_begin(&s);
    for (int i = 0; i < n; i++) comm_mqtt_session_subscribe_sent(&s, i, 20 + i);
    CHECK(comm_mqtt_session_on_suback(&s, 20, true) == COMM_MQTT_SUB_PENDING);
    CHECK(comm_mqtt_session_on_suback(&s, 21, false) == COMM_MQTT_SUB_FAILED);
    for (int i = 2; i < n; i++) comm_mqtt_session_on_suback(&s, 20 + i, true);
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_FAILED);
    CHECK(s.stats.subscribe_failed == 1);

    // A subscription the client could not send also fails the session.
    comm_mqtt_session_begin(&s);
    comm_mqtt_session_subscribe_sent(&s, 0, -1);
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_FAILED && s.stats.subscribe_failed == 2);

    // Acknowledgements from an earlier session mean nothing in the next one.
    comm_mqtt_session_begin(&s);
    for (int i = 0; i < n; i++) comm_mqtt_session_subscribe_sent(&s, i, 500 + i);
    comm_mqtt_session_begin(&s);                                                           // reconnect before the acks arrived
    for (int i = 0; i < n; i++) CHECK(comm_mqtt_session_on_suback(&s, 500 + i, true) == COMM_MQTT_SUB_PENDING);
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_PENDING);
    CHECK(s.stats.sessions == 5);

    // After the session ends nothing is ready or active.
    ready_session(&s, m);
    CHECK(comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_READY);
    comm_mqtt_session_end(&s);
    CHECK(!comm_mqtt_session_active(&s) && comm_mqtt_session_sub_state(&s) == COMM_MQTT_SUB_PENDING);
    CHECK(comm_mqtt_session_on_suback(&s, 100, true) == COMM_MQTT_SUB_PENDING);
}

static void fragments(const comm_mapping_t *m) {
    comm_mqtt_session_t s;
    comm_mqtt_message_t msg;
    ready_session(&s, m);
    const char *topic = m->signals[0].mqtt_topic;

    CHECK(whole(&s, topic, "1500", false, &msg) == COMM_MQTT_FRAG_MESSAGE);
    CHECK(!std::strcmp(msg.topic, topic) && msg.length == 4 && !std::memcmp(msg.payload, "1500", 4) && !msg.retained);
    CHECK(whole(&s, topic, "-7.5", true, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.retained);   // retained flag is forwarded

    // The result is identical however the payload is cut.
    for (size_t piece : {1u, 2u, 3u, 100u}) {
        const comm_mqtt_frag_result_t r = pieces(&s, topic, "12345.678", piece, false, &msg);
        CHECK(r == COMM_MQTT_FRAG_MESSAGE);
        CHECK(msg.length == 9 && !std::memcmp(msg.payload, "12345.678", 9) && !std::strcmp(msg.topic, topic));
    }
    // A partial message hands nothing on until the last byte.
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 4, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 4, false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 4);

    // An empty payload is a complete message (a signal that is missing).
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), nullptr, 0, 0, 0, false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 0);

    // A new first fragment replaces a message that never finished.
    const uint32_t aborted = s.stats.aborted;
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 4, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(whole(&s, topic, "99", false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 2 && !std::memcmp(msg.payload, "99", 2));
    CHECK(s.stats.aborted == aborted + 1);

    // Continuation without a start, out-of-order offset, changed total, overrun: dropped and counted.
    uint32_t malformed = s.stats.malformed;
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);
    CHECK(s.stats.malformed == malformed + 1);
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 6, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("56"), 2, 4, 6, false, &msg) == COMM_MQTT_FRAG_DROPPED);   // skipped bytes 2..3
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 6, false, &msg) == COMM_MQTT_FRAG_DROPPED);   // rest of a broken message is swallowed
    CHECK(whole(&s, topic, "5", false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 1);                        // and the next message is fine
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 6, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 5, false, &msg) == COMM_MQTT_FRAG_DROPPED);   // total changed
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12345"), 5, 0, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);  // more bytes than total
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 1, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);    // first fragment with an offset
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), nullptr, 2, 0, 2, false, &msg) == COMM_MQTT_FRAG_DROPPED);     // length without bytes
    CHECK(comm_mqtt_session_fragment(&s, topic, 0, u8("1"), 1, 0, 1, false, &msg) == COMM_MQTT_FRAG_DROPPED);                    // empty topic
    char longtopic[COMM_TOPIC_MAX + 8];
    std::memset(longtopic, 'a', sizeof longtopic);
    CHECK(comm_mqtt_session_fragment(&s, longtopic, sizeof longtopic, u8("1"), 1, 0, 1, false, &msg) == COMM_MQTT_FRAG_DROPPED);  // topic does not fit
    CHECK(s.stats.malformed > malformed);

    // Oversized payload: bounded buffer, the message arrives as one unparsable payload.
    std::string big(COMM_MQTT_MAX_PAYLOAD + 40, '7');
    comm_mqtt_frag_result_t r = pieces(&s, topic, big.c_str(), 16, false, &msg);
    CHECK(r == COMM_MQTT_FRAG_MESSAGE && msg.length == 1 && msg.payload[0] == '!' && !std::strcmp(msg.topic, topic));
    CHECK(s.stats.oversized == 1);
    std::string exact(COMM_MQTT_MAX_PAYLOAD, '7');                                          // exactly the limit is still delivered whole
    r = pieces(&s, topic, exact.c_str(), 16, false, &msg);
    CHECK(r == COMM_MQTT_FRAG_MESSAGE && msg.length == (size_t)COMM_MQTT_MAX_PAYLOAD && msg.payload[0] == '7');
    CHECK(s.stats.oversized == 1);
}

static void generations(const comm_mapping_t *m) {
    comm_mqtt_session_t s;
    comm_mqtt_message_t msg;
    comm_mqtt_session_init(&s, m, nullptr);
    const char *topic = m->signals[0].mqtt_topic;

    // No session: data is dropped and counted, never delivered.
    CHECK(whole(&s, topic, "1", false, &msg) == COMM_MQTT_FRAG_DROPPED && s.stats.dropped_no_session == 1);

    comm_mqtt_session_begin(&s);
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 4, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    comm_mqtt_session_end(&s);                                                              // connection lost mid message
    CHECK(s.stats.aborted == 1);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);
    CHECK(s.stats.dropped_no_session == 2);

    // The tail of a message from the old session must not complete in the new one.
    comm_mqtt_session_begin(&s);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);
    CHECK(whole(&s, topic, "9", false, &msg) == COMM_MQTT_FRAG_MESSAGE);

    // Begin again while a message is half received: the half message is gone.
    CHECK(comm_mqtt_session_fragment(&s, topic, std::strlen(topic), u8("12"), 2, 0, 4, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(comm_mqtt_session_begin(&s) > 1);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, u8("34"), 2, 2, 4, false, &msg) == COMM_MQTT_FRAG_DROPPED);
}

static void backoff() {
    CHECK(comm_mqtt_reconnect_delay_ms(0) == 1000 && comm_mqtt_reconnect_delay_ms(1) == 2000);
    CHECK(comm_mqtt_reconnect_delay_ms(2) == 4000 && comm_mqtt_reconnect_delay_ms(4) == 16000);
    CHECK(comm_mqtt_reconnect_delay_ms(5) == 30000 && comm_mqtt_reconnect_delay_ms(6) == 30000);
    CHECK(comm_mqtt_reconnect_delay_ms(31) == 30000 && comm_mqtt_reconnect_delay_ms(1000000) == 30000);
    CHECK(comm_mqtt_reconnect_delay_ms(0xFFFFFFFFu) == 30000);
}

// The shared fixtures, delivered the way the broker client does it (fragmented, through the
// session), must give exactly the expected canonical data and the same data as direct delivery.
static void fixtures_through_session(const comm_mapping_t *m) {
    for (size_t piece : {1u, 2u, 5u, 1000u}) {
        for (int f = 0; f < FX_FIXTURE_COUNT; f++) {
            const FxFixture &fx = fx_fixtures[f];
            CommunicationAdapter a, direct;
            comm_config_t cfg = {COMM_TRANSPORT_MQTT, m, fx.heartbeat_timeout_ms, fx_registry(m)};
            comm_config_t cfg_direct = cfg;
            cfg_direct.registry = fx_registry(m);          // each adapter owns its own registry
            CHECK(a.start(cfg, 0) == COMM_OK && direct.start(cfg_direct, 0) == COMM_OK);
            comm_mqtt_session_t s;
            ready_session(&s, m);
            a.on_mqtt_connection(0, true);
            direct.on_mqtt_connection(0, true);
            for (int i = 0; i < fx.entry_count; i++) {
                const FxEntry &e = fx.entries[i];
                if (e.kind == FX_MQTT) {
                    comm_mqtt_message_t msg;
                    const comm_mqtt_frag_result_t r = pieces(&s, e.topic, e.payload, piece, false, &msg);
                    CHECK(r == COMM_MQTT_FRAG_MESSAGE);
                    if (r == COMM_MQTT_FRAG_MESSAGE) a.on_mqtt_message(e.t_ms, msg.topic, msg.payload, msg.length, msg.retained);
                    direct.on_mqtt_message(e.t_ms, e.topic, u8(e.payload), std::strlen(e.payload), false);
                } else if (e.kind == FX_EXPECT) {
                    comm_live_data_t got, ref;
                    a.snapshot(e.t_ms, &got);
                    direct.snapshot(e.t_ms, &ref);
                    CHECK(got.source == e.source && ref.source == e.source);
                    for (int k = 0; k < m->signal_count; k++) {
                        CHECK(got.signals[k].state == e.state[k] && ref.signals[k].state == e.state[k]);
                        const bool nan = std::isnan(e.value[k]);
                        CHECK(std::isnan(got.signals[k].value) == nan);
                        if (!nan) CHECK(got.signals[k].value == e.value[k] && got.signals[k].value == ref.signals[k].value);
                    }
                }
            }
        }
    }
}

// Session lifecycle against a running adapter: connect, data, lost connection, retained replay
// after the reconnect, oversized payload.
static void lifecycle(const comm_mapping_t *m) {
    CommunicationAdapter a;
    comm_config_t cfg = {COMM_TRANSPORT_MQTT, m, 30000, fx_registry(m)};
    CHECK(a.start(cfg, 0) == COMM_OK);
    comm_mqtt_session_t s;
    comm_mqtt_message_t msg;
    const char *hb = m->mqtt_heartbeat_topic;
    const char *topic = m->signals[0].mqtt_topic;
    comm_live_data_t d;

    // Subscribed but data arriving before the session is ready is not input.
    comm_mqtt_session_init(&s, m, nullptr);
    comm_mqtt_session_begin(&s);
    CHECK(whole(&s, topic, "100", false, &msg) == COMM_MQTT_FRAG_MESSAGE);
    CHECK(!a.on_mqtt_message(1000, msg.topic, msg.payload, msg.length, false));            // adapter has no session yet
    const comm_diagnostics_t dg = a.diagnostics(1000);
    CHECK(dg.mqtt_dropped_disconnected == 1);
    for (int i = 0; i < comm_mqtt_session_topic_count(&s); i++) comm_mqtt_session_subscribe_sent(&s, i, 1 + i);
    comm_mqtt_sub_state_t st = COMM_MQTT_SUB_PENDING;
    for (int i = 0; i < comm_mqtt_session_topic_count(&s); i++) st = comm_mqtt_session_on_suback(&s, 1 + i, true);
    CHECK(st == COMM_MQTT_SUB_READY);
    a.on_mqtt_connection(1000, true);

    CHECK(whole(&s, hb, "1", false, &msg) == COMM_MQTT_FRAG_MESSAGE && a.on_mqtt_message(1000, msg.topic, msg.payload, msg.length, false));
    CHECK(whole(&s, topic, "100", false, &msg) == COMM_MQTT_FRAG_MESSAGE && a.on_mqtt_message(1100, msg.topic, msg.payload, msg.length, false));
    a.snapshot(1200, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE && d.signals[0].state == COMM_STATE_VALID && d.signals[0].value == 100.0);

    // Oversized payload on a known topic makes the signal invalid, it does not keep the old value.
    std::string big(COMM_MQTT_MAX_PAYLOAD + 1, '1');
    CHECK(pieces(&s, topic, big.c_str(), 10, false, &msg) == COMM_MQTT_FRAG_MESSAGE);
    a.on_mqtt_message(1300, msg.topic, msg.payload, msg.length, false);
    a.snapshot(1400, &d);
    CHECK(d.signals[0].state == COMM_STATE_INVALID && std::isnan(d.signals[0].value));

    // Connection lost: the session ends, a late fragment is not delivered, data goes stale with the source.
    comm_mqtt_session_end(&s);
    a.on_mqtt_connection(2000, false);
    CHECK(whole(&s, topic, "5", false, &msg) == COMM_MQTT_FRAG_DROPPED);
    a.snapshot(2100, &d);
    CHECK(d.source == COMM_SOURCE_LOST && d.signals[0].state != COMM_STATE_VALID);

    // Reconnect: the broker replays retained values, which must never look fresh.
    comm_mqtt_session_begin(&s);
    for (int i = 0; i < comm_mqtt_session_topic_count(&s); i++) comm_mqtt_session_subscribe_sent(&s, i, 50 + i);
    for (int i = 0; i < comm_mqtt_session_topic_count(&s); i++) st = comm_mqtt_session_on_suback(&s, 50 + i, true);
    CHECK(st == COMM_MQTT_SUB_READY);
    a.on_mqtt_connection(3000, true);
    CHECK(whole(&s, topic, "100", true, &msg) == COMM_MQTT_FRAG_MESSAGE);
    CHECK(!a.on_mqtt_message(3010, msg.topic, msg.payload, msg.length, msg.retained));
    CHECK(whole(&s, hb, "2", true, &msg) == COMM_MQTT_FRAG_MESSAGE);
    CHECK(!a.on_mqtt_message(3020, msg.topic, msg.payload, msg.length, msg.retained));
    a.snapshot(3100, &d);
    CHECK(d.source != COMM_SOURCE_ALIVE && d.signals[0].state != COMM_STATE_VALID);
    // Live data after the retained replay recovers it.
    CHECK(whole(&s, hb, "3", false, &msg) == COMM_MQTT_FRAG_MESSAGE && a.on_mqtt_message(3200, msg.topic, msg.payload, msg.length, false));
    CHECK(whole(&s, topic, "101", false, &msg) == COMM_MQTT_FRAG_MESSAGE && a.on_mqtt_message(3300, msg.topic, msg.payload, msg.length, false));
    a.snapshot(3400, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE && d.signals[0].state == COMM_STATE_VALID && d.signals[0].value == 101.0);
}

struct Kv { const char *key, *value; };
static comm_kv_result_t kv_get(void *ctx, const char *key, char *out, size_t cap) {
    const std::vector<Kv> &items = *(const std::vector<Kv> *)ctx;
    for (const Kv &kv : items)
        if (!std::strcmp(kv.key, key)) {
            if (std::strlen(kv.value) >= cap) return COMM_KV_ERROR;
            std::strcpy(out, kv.value);
            return COMM_KV_OK;
        }
    return COMM_KV_ABSENT;
}

static void named_subscription_plan(const comm_mapping_t *m) {
    comm_mqtt_session_t s;
    comm_mqtt_session_init(&s, m, "bench/hmi");
    const int n = comm_mqtt_session_topic_count(&s);
    CHECK(n == m->signal_count + 5);
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, n - 4), "bench/hmi/+/set") && !std::strcmp(comm_mqtt_session_topic(&s, n - 3), "bench/hmi/+/read"));
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, n - 2), "bench/hmi/_dir/page") && !std::strcmp(comm_mqtt_session_topic(&s, n - 1), "bench/hmi/_dir/field"));
    // never the reply topics: the HMI cannot hear itself
    for (int i = 0; i < n; i++) CHECK(!std::strstr(comm_mqtt_session_topic(&s, i), "/ack") && !std::strstr(comm_mqtt_session_topic(&s, i), "/state") &&
                         !std::strstr(comm_mqtt_session_topic(&s, i), "/rows") && !std::strstr(comm_mqtt_session_topic(&s, i), "/text"));
    // the filters depend only on the prefix (an unassigned mapping cannot start the adapter anyway)
    comm_mqtt_session_t blank;
    comm_mqtt_session_init(&blank, comm_production_mapping(), "bench/hmi");
    CHECK(comm_mqtt_session_topic_count(&blank) == 4);
    comm_mqtt_session_init(&s, m, "");
    CHECK(comm_mqtt_session_topic_count(&s) == m->signal_count + 1);

    comm_mqtt_session_init_manifest(&s, m, "bench/hmi", true);
    const int nm = comm_mqtt_session_topic_count(&s);
    CHECK(nm == n + 4);
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, nm - 4), "bench/hmi/_mgmt/manifest/begin"));
    CHECK(!std::strcmp(comm_mqtt_session_topic(&s, nm - 1), "bench/hmi/_mgmt/manifest/abort"));
    comm_mqtt_session_begin(&s);
    const char *management = "bench/hmi/_mgmt/manifest/chunk";
    std::string big_frame(96, '1'); comm_mqtt_message_t msg{};
    CHECK(comm_mqtt_session_fragment(&s, management, std::strlen(management),
         (const uint8_t *)big_frame.data(), 48, 0, 96, false, &msg) == COMM_MQTT_FRAG_NEED_MORE);
    CHECK(comm_mqtt_session_fragment(&s, nullptr, 0, (const uint8_t *)big_frame.data()+48,
         48, 48, 96, false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 96);
    CHECK(comm_mqtt_session_fragment(&s, m->mqtt_heartbeat_topic, std::strlen(m->mqtt_heartbeat_topic),
         (const uint8_t *)big_frame.data(), 96, 0, 96, false, &msg) == COMM_MQTT_FRAG_MESSAGE && msg.length == 1);
    // Reply fence (#70): a reply may only go into the session its request came from.
    comm_mqtt_session_init(&s, m, "bench/hmi");
    CHECK(!comm_mqtt_session_reply_valid(&s, 0));                       // no session yet
    const uint32_t g1 = comm_mqtt_session_begin(&s);
    CHECK(comm_mqtt_session_reply_valid(&s, g1) && comm_mqtt_session_generation(&s) == g1);
    comm_mqtt_session_end(&s);
    CHECK(!comm_mqtt_session_reply_valid(&s, g1));                      // the session ended between take and publish
    const uint32_t g2 = comm_mqtt_session_begin(&s);
    CHECK(g2 != g1 && !comm_mqtt_session_reply_valid(&s, g1) && comm_mqtt_session_reply_valid(&s, g2));   // never into a later one
}

static void network() {
    static comm_settings_t st;
    std::vector<Kv> base = {{"transport", "mqtt"}, {"t_hb", "site/a/hb"}, {"t0", "site/a/pv"}, {"t1", "site/a/grid"}, {"t2", "site/a/house"},
        {"t3", "site/a/l1a"}, {"t4", "site/a/l2a"}, {"t5", "site/a/l3a"}, {"t6", "site/a/l1w"}, {"t7", "site/a/l2w"}, {"t8", "site/a/l3w"},
        {"t9", "site/a/pvd"}, {"t10", "site/a/housed"}, {"t11", "site/a/vt"}, {"t12", "site/a/nt"}, {"t13", "site/a/batw"}, {"t14", "site/a/soc"}};
    auto with = [&](std::vector<Kv> extra) { std::vector<Kv> v = base; v.insert(v.end(), extra.begin(), extra.end()); return v; };
    auto load = [&](std::vector<Kv> v) { return comm_settings_load(&st, kv_get, &v); };

    // Topics alone are not a network assignment: the settings load, the driver refuses to start.
    CHECK(load(base) == COMM_OK);
    CHECK(comm_network_validate(&st.net) == COMM_ERR_NETWORK);

    std::vector<Kv> good = with({{"wifi_ssid", "HouseNet"}, {"wifi_pass", "correct horse"}, {"mqtt_uri", "mqtt://broker.local:1883"},
                                 {"mqtt_user", "hmi"}, {"mqtt_pass", "secret"}, {"mqtt_cid", "hmi-1"}});
    CHECK(load(good) == COMM_OK && comm_network_validate(&st.net) == COMM_OK);
    CHECK(!std::strcmp(st.net.wifi_ssid, "HouseNet") && !std::strcmp(st.net.mqtt_uri, "mqtt://broker.local:1883"));
    CHECK(!std::strcmp(st.net.mqtt_user, "hmi") && !std::strcmp(st.net.mqtt_pass, "secret") && !std::strcmp(st.net.mqtt_client_id, "hmi-1"));

    // Named operations (#70) are off unless a valid prefix is stored.
    CHECK(load(good) == COMM_OK && st.named_prefix[0] == 0);
    { std::vector<Kv> v = good; v.push_back({"mqtt_prefix", "bench/hmi"}); CHECK(load(v) == COMM_OK && !std::strcmp(st.named_prefix, "bench/hmi")); }
    for (const char *badp : {"/x", "x/", "a//b", "a/+", "a#", "has space", "0123456789012345678901234567890123"}) {
        std::vector<Kv> v = good; v.push_back({"mqtt_prefix", badp});
        CHECK(load(v) == COMM_ERR_SETTING);
    }

    // Open network and anonymous broker are explicit by absence.
    CHECK(load(with({{"wifi_ssid", "Open"}, {"mqtt_uri", "mqtts://broker.local"}})) == COMM_OK && comm_network_validate(&st.net) == COMM_OK);
    CHECK(st.net.wifi_pass[0] == 0 && st.net.mqtt_user[0] == 0);

    // Missing pieces.
    CHECK(load(with({{"mqtt_uri", "mqtt://b"}})) == COMM_OK && comm_network_validate(&st.net) == COMM_ERR_NETWORK);          // no SSID
    CHECK(load(with({{"wifi_ssid", "x"}})) == COMM_OK && comm_network_validate(&st.net) == COMM_ERR_NETWORK);                // no broker

    // Malformed values are errors, never coerced.
    const char *bad_uris[] = {"http://b", "mqtt://", "mqtt://user:pw@b", "mqtt:/b", "b:1883", "mqtt://b b", "mqtt://b/#", "mqtt://b:99999", "mqtt://b:0", "mqtt://b:x", "ws://b"};
    for (const char *u : bad_uris) CHECK(load(with({{"wifi_ssid", "x"}, {"mqtt_uri", u}})) == COMM_ERR_SETTING);
    CHECK(load(with({{"wifi_ssid", "x"}, {"mqtt_uri", "mqtt://b"}, {"wifi_pass", "short"}})) == COMM_ERR_SETTING);          // WPA2 needs 8..63
    CHECK(load(with({{"wifi_ssid", "x"}, {"mqtt_uri", "mqtt://b"}, {"mqtt_pass", "p"}})) == COMM_ERR_SETTING);               // password without user
    CHECK(load(with({{"wifi_ssid", "x"}, {"mqtt_uri", "mqtt://b"}, {"mqtt_cid", "bad id"}})) == COMM_ERR_SETTING);
    CHECK(load(with({{"wifi_ssid", ""}, {"mqtt_uri", "mqtt://b"}})) == COMM_ERR_SETTING);                                    // present but empty
    std::string ssid33(33, 's');
    CHECK(load(with({{"wifi_ssid", ssid33.c_str()}, {"mqtt_uri", "mqtt://b"}})) == COMM_ERR_SETTING);
    std::string ssid32(32, 's');
    CHECK(load(with({{"wifi_ssid", ssid32.c_str()}, {"mqtt_uri", "mqtt://b"}})) == COMM_OK);

    // The RTU transport never reads or needs any of this.
    std::vector<Kv> rtu = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "19200"}, {"rtu_par", "even"}, {"wifi_ssid", "x"}};
    CHECK(comm_settings_load(&st, kv_get, &rtu) == COMM_OK && st.net.wifi_ssid[0] == 0);
    CHECK(!std::strcmp(comm_error_name(COMM_ERR_NETWORK), "network"));
}

int run_mqtt_cases(const comm_mapping_t *m) {
    bad = 0;
    plan_and_subscriptions(m);
    fragments(m);
    generations(m);
    backoff();
    fixtures_through_session(m);
    lifecycle(m);
    named_subscription_plan(m);
    network();
    return bad;
}
