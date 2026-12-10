// The live energy update topic (#104): one MQTT message, smarthome.energy.update/1, feeds every
// production energy signal in one registry batch and proves the source alive.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "communication_gmr.h"
#include "communication_mqtt_session.h"
#include "communication_settings.h"
#include "fixture_types.h"
#include "gmr_data.h"
#include "gmr_management.h"
#include "gmr_registry.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL energy_live_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

namespace {

struct Kv { const char *key, *value; };
struct Store { const Kv *items; int count; };
comm_kv_result_t get(void *ctx, const char *key, char *out, size_t cap) {
    const Store *s = (const Store *)ctx;
    for (int i = 0; i < s->count; i++)
        if (!std::strcmp(s->items[i].key, key)) {
            if (std::strlen(s->items[i].value) >= cap) return COMM_KV_ERROR;
            std::strcpy(out, s->items[i].value);
            return COMM_KV_OK;
        }
    return COMM_KV_ABSENT;
}
template <size_t N> comm_error_t live(comm_settings_t *out, const Kv (&items)[N]) {
    Store s = {items, (int)N};
    return comm_settings_load_live_mqtt(out, get, &s);
}
template <size_t N> comm_error_t strict(comm_settings_t *out, const Kv (&items)[N]) {
    Store s = {items, (int)N};
    return comm_settings_load(out, get, &s);
}

const char *const kIds[] = {"pv_power", "grid_power", "house_power", "l1_current", "l2_current", "l3_current",
                            "l1_power", "l2_power", "l3_power", "pv_today_energy", "house_today_energy",
                            "tariff_high_energy", "tariff_low_energy", "battery_power", "battery_soc"};
enum { kCount = sizeof kIds / sizeof kIds[0] };

int index_of(const comm_live_data_t &d, const char *id) {
    for (int i = 0; i < d.count; i++)
        if (!std::strcmp(d.signals[i].id, id)) return i;
    return -1;
}
bool mq(CommunicationAdapter &a, uint64_t t, const char *topic, const std::string &p, bool retained = false) {
    return a.on_mqtt_message(t, topic, (const uint8_t *)p.data(), p.size(), retained);
}
comm_signal_state_t state(CommunicationAdapter &a, uint64_t t, const char *id, double *v = nullptr) {
    comm_live_data_t d;
    a.snapshot(t, &d);
    const int i = index_of(d, id);
    if (i < 0) return (comm_signal_state_t)-1;
    if (v) *v = d.signals[i].value;
    return d.signals[i].state;
}

const char kFull[] =
    "{\"v\":1,\"pv_w\":3200,\"grid_w\":-450,\"house_w\":2750,\"l1_a\":4.2,\"l2_a\":0,\"l3_a\":3.1,"
    "\"l1_w\":900,\"l2_w\":-1500,\"l3_w\":150,\"pv_today_kwh\":12.345,\"house_today_kwh\":8.5,"
    "\"vt_kwh\":1234.567,\"nt_kwh\":987.001,\"battery_w\":-1200,\"battery_pct\":55.5}";

const Kv kNetwork[] = {{"transport", "mqtt"}, {"wifi_ssid", "test-network"}, {"mqtt_uri", "mqtt://192.168.1.25:1883"},
                       {"t_energy", "test/energy"}};

void production_mapping_carries_every_message_field() {
    const comm_mapping_t *m = comm_production_mapping();
    CHECK(m->signal_count == kCount && m->mqtt_energy_topic == nullptr);
    for (int i = 0; i < kCount && i < m->signal_count; i++) CHECK(!std::strcmp(m->signals[i].id, kIds[i]));
}

void settings() {
    static comm_settings_t st;
    CHECK(live(&st, kNetwork) == COMM_OK);
    CHECK(st.mapping.mqtt_energy_topic && !std::strcmp(st.mapping.mqtt_energy_topic, "test/energy"));
    CHECK(st.mapping.mqtt_heartbeat_topic == nullptr);
    for (int i = 0; i < st.mapping.signal_count; i++) CHECK(st.signals[i].mqtt_topic == nullptr);
    // Live telemetry has one topic only: the old per-signal and heartbeat keys are not read any more.
    const Kv old[] = {{"transport", "mqtt"}, {"wifi_ssid", "test-network"}, {"mqtt_uri", "mqtt://b"},
                      {"t_hb", "test/hb"}, {"t0", "test/pv"}, {"t1", "test/grid"}};
    CHECK(live(&st, old) == COMM_OK);
    CHECK(st.mapping.mqtt_energy_topic == nullptr && st.mapping.mqtt_heartbeat_topic == nullptr && st.signals[0].mqtt_topic == nullptr);
    // A broker without a topic is still a valid (silent) live setup.
    const Kv broker_only[] = {{"transport", "mqtt"}, {"wifi_ssid", "test-network"}, {"mqtt_uri", "mqtt://b"}};
    CHECK(live(&st, broker_only) == COMM_OK && st.mapping.mqtt_energy_topic == nullptr);
    // Exact topics only, as for every other topic.
    for (const char *t : {"test/#", "test/+/energy", "", "test/energy\n"}) {
        const Kv k[] = {{"transport", "mqtt"}, {"wifi_ssid", "x"}, {"mqtt_uri", "mqtt://b"}, {"t_energy", t}};
        CHECK(live(&st, k) == COMM_ERR_SETTING);
    }
    // Outside live mode the update topic replaces the heartbeat and all signal topics; it never mixes with them.
    const Kv strict_energy[] = {{"transport", "mqtt"}, {"t_energy", "site/energy"}};
    CHECK(strict(&st, strict_energy) == COMM_OK && !std::strcmp(st.mapping.mqtt_energy_topic, "site/energy"));
    const Kv mixed[] = {{"transport", "mqtt"}, {"t_energy", "site/energy"}, {"t_hb", "site/hb"}};
    CHECK(strict(&st, mixed) == COMM_ERR_DUPLICATE_ID);
    const Kv mixed_signal[] = {{"transport", "mqtt"}, {"t_energy", "site/energy"}, {"t0", "site/pv"}};
    CHECK(strict(&st, mixed_signal) == COMM_ERR_DUPLICATE_ID);
}

void validation() {
    comm_mapping_t m = *comm_production_mapping();
    comm_signal_def_t s[COMM_MAX_SIGNALS];
    std::memcpy(s, m.signals, sizeof(comm_signal_def_t) * m.signal_count);
    m.signals = s;
    comm_config_t c = {COMM_TRANSPORT_MQTT, &m, 30000, nullptr};
    CHECK(comm_validate_config(&c) == COMM_ERR_UNASSIGNED_MQTT);
    m.mqtt_energy_topic = "test/energy";
    CHECK(comm_validate_config(&c) == COMM_OK);
    s[0].mqtt_topic = "test/pv";
    CHECK(comm_validate_config(&c) == COMM_ERR_DUPLICATE_ID);
    s[0].mqtt_topic = nullptr;
    m.mqtt_heartbeat_topic = "test/energy";
    CHECK(comm_validate_config(&c) == COMM_ERR_DUPLICATE_ID);
    // Live telemetry refuses a per-signal or heartbeat topic even without the update topic.
    CommunicationAdapter a;
    m.mqtt_energy_topic = nullptr;
    m.mqtt_heartbeat_topic = "test/hb";
    c.registry = fx_registry(&m);
    CHECK(a.start(c, 0, true) == COMM_ERR_SETTING);
    m.mqtt_heartbeat_topic = nullptr;
    s[1].mqtt_topic = "test/grid";
    CHECK(a.start(c, 0, true) == COMM_ERR_SETTING);
    s[1].mqtt_topic = nullptr;
    CHECK(a.start(c, 0, true) == COMM_OK);
    a.stop(0);
}

void subscription_plan() {
    static comm_settings_t st;
    CHECK(live(&st, kNetwork) == COMM_OK);
    static comm_mqtt_session_t s;
    comm_mqtt_session_init(&s, &st.mapping, nullptr);
    CHECK(comm_mqtt_session_topic_count(&s) == 1 && !std::strcmp(comm_mqtt_session_topic(&s, 0), "test/energy"));
    // A whole contract-sized message is reassembled from fragments; one byte more is handed on as invalid.
    comm_mqtt_session_begin(&s);
    comm_mqtt_session_subscribe_sent(&s, 0, 7);
    CHECK(comm_mqtt_session_on_suback(&s, 7, true) == COMM_MQTT_SUB_READY);
    std::string big(2048, ' ');
    big.replace(0, sizeof kFull - 1, kFull);
    comm_mqtt_message_t msg;
    comm_mqtt_frag_result_t r = COMM_MQTT_FRAG_NEED_MORE;
    for (size_t off = 0; off < big.size(); off += 500) {
        const size_t n = big.size() - off < 500 ? big.size() - off : 500;
        r = comm_mqtt_session_fragment(&s, off ? nullptr : "test/energy", off ? 0 : 11, (const uint8_t *)big.data() + off,
                                       n, off, big.size(), false, &msg);
    }
    CHECK(r == COMM_MQTT_FRAG_MESSAGE && msg.length == 2048 && !std::memcmp(msg.payload, kFull, sizeof kFull - 1));
    big.push_back(' ');
    r = comm_mqtt_session_fragment(&s, "test/energy", 11, (const uint8_t *)big.data(), big.size(), 0, big.size(), false, &msg);
    CHECK(r == COMM_MQTT_FRAG_MESSAGE && msg.length == 1 && msg.payload[0] == '!');
    // Other topics keep the small limit.
    std::string other(65, '1');
    r = comm_mqtt_session_fragment(&s, "test/other", 10, (const uint8_t *)other.data(), other.size(), 0, other.size(), false, &msg);
    CHECK(r == COMM_MQTT_FRAG_MESSAGE && msg.length == 1);
}

void one_message_feeds_everything() {
    static comm_settings_t st;
    CHECK(live(&st, kNetwork) == COMM_OK);
    st.config.registry = fx_registry(&st.mapping);
    CommunicationAdapter a;
    CHECK(a.start(st.config, 0, true) == COMM_OK);
    a.on_mqtt_connection(0, true);
    comm_live_data_t d;
    a.snapshot(0, &d);
    CHECK(d.source == COMM_SOURCE_NO_DATA && d.count == kCount);

    // A retained replay is not input and proves nothing.
    CHECK(!mq(a, 5, "test/energy", kFull, true));
    a.snapshot(5, &d);
    CHECK(d.source == COMM_SOURCE_NO_DATA && state(a, 5, "pv_power") == COMM_STATE_MISSING);

    // One message: every field at once, exact values, and the source is alive.
    const comm_diagnostics_t before = a.diagnostics(10);
    CHECK(mq(a, 10, "test/energy", kFull));
    a.snapshot(10, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE);
    const double expect[kCount] = {3200, -450, 2750, 4.2, 0, 3.1, 900, -1500, 150, 12.345, 8.5, 1234.567, 987.001, -1200, 55.5};
    for (int i = 0; i < kCount; i++) {
        double v = NAN;
        CHECK(state(a, 10, kIds[i], &v) == COMM_STATE_VALID);
        CHECK(v == expect[i]);
    }
    const comm_diagnostics_t after = a.diagnostics(10);
    CHECK(after.heartbeats == before.heartbeats + 1 && after.updates_accepted == before.updates_accepted + 1);
    CHECK(after.gmr_write_failures == 0);
    // Every signal of that message carries the same receive time: one batch.
    for (int i = 0; i < d.count; i++) CHECK(d.signals[i].updated_ms == 10);

    // Absent and null fields become missing, a bad one invalid; the rest of the message still counts.
    CHECK(mq(a, 2000, "test/energy", "{\"v\":1,\"pv_w\":100,\"grid_w\":null,\"house_w\":\"x\",\"battery_pct\":101}"));
    double v = 0;
    CHECK(state(a, 2000, "pv_power", &v) == COMM_STATE_VALID && v == 100);
    CHECK(state(a, 2000, "grid_power") == COMM_STATE_MISSING && state(a, 2000, "l1_current") == COMM_STATE_MISSING);
    CHECK(state(a, 2000, "house_power") == COMM_STATE_INVALID && state(a, 2000, "battery_soc") == COMM_STATE_INVALID);
    CHECK(state(a, 2000, "pv_today_energy") == COMM_STATE_MISSING);

    // A rejected message makes everything invalid (never the old values) but still shows the source is there.
    const uint32_t rejected = a.diagnostics(3000).updates_rejected;
    CHECK(!mq(a, 3000, "test/energy", "{\"v\":2,\"pv_w\":100}"));
    for (int i = 0; i < kCount; i++) CHECK(state(a, 3000, kIds[i]) == COMM_STATE_INVALID);
    a.snapshot(3000, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE && a.diagnostics(3000).updates_rejected == rejected + 1);
    CHECK(a.diagnostics(3000).mqtt_bad_payload >= 1);
    // An oversized message reaches the adapter as "!" and is rejected the same way.
    CHECK(!mq(a, 3500, "test/energy", "!"));
    CHECK(state(a, 3500, "pv_power") == COMM_STATE_INVALID);

    // Recovery, then silence past the timeout (30 s; age == timeout is still fresh).
    CHECK(mq(a, 4000, "test/energy", kFull));
    CHECK(state(a, 34000, "grid_power", &v) == COMM_STATE_VALID && v == -450);
    CHECK(state(a, 34001, "grid_power") == COMM_STATE_STALE && state(a, 34001, "battery_soc") == COMM_STATE_STALE);
    a.snapshot(34001, &d);
    CHECK(d.source == COMM_SOURCE_LOST);
    CHECK(mq(a, 35000, "test/energy", kFull) && state(a, 35000, "pv_power") == COMM_STATE_VALID);

    // Other topics are not input; losing the connection makes every value stale.
    CHECK(!mq(a, 35100, "test/other", "1"));
    a.on_mqtt_connection(35200, false);
    CHECK(state(a, 35200, "pv_power") == COMM_STATE_STALE);
    a.stop(36000);
}

// The consumer list of the message: eight fixed slots, a name (text) and a power (W) each.
std::string slot_name(int k, bool power) {
    return "energy.consumer_" + std::to_string(k) + (power ? "_power" : "_name");
}
gmr_t *energy_registry() {
    gmr_t *r = gmr_create(32);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_OK);
    return r;
}
gmr_sample_t read(gmr_t *r, const std::string &name, uint64_t t) {
    gmr_sample_t s;
    std::memset(&s, 0, sizeof s);
    s.quality = (gmr_quality_t)-1;
    gmr_handle_t h = 0;
    if (gmr_find(r, GMR_LOCAL, name.c_str(), &h) == GMR_OK) gmr_read(r, GMR_LOCAL, h, t, &s);
    return s;
}
bool text_is(gmr_t *r, int k, uint64_t t, const char *name) {
    const gmr_sample_t s = read(r, slot_name(k, false), t);
    return s.quality == GMR_VALID && s.type == GMR_TEXT && !std::strcmp(s.value.text, name) && s.received_ms == t;
}
gmr_quality_t quality(gmr_t *r, int k, bool power, uint64_t t) { return read(r, slot_name(k, power), t).quality; }

void consumer_entities() {
    gmr_t *r = energy_registry();
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_OK);              // idempotent
    for (int k = 1; k <= COMM_GMR_CONSUMER_SLOTS; k++) {
        gmr_handle_t h = 0;
        gmr_descriptor_t d;
        CHECK(gmr_find(r, GMR_LOCAL, slot_name(k, false).c_str(), &h) == GMR_OK);
        CHECK(h == (gmr_handle_t)(COMM_GMR_CONSUMER_FIRST_HANDLE + 2 * (k - 1)));
        CHECK(gmr_describe(r, GMR_LOCAL, h, &d) == GMR_OK && d.type == GMR_TEXT && !d.range_enabled);
        CHECK(d.write_mask == GMR_TRANSPORT && !d.modbus_mapped && !d.mqtt_topic[0]);
        CHECK(gmr_find(r, GMR_LOCAL, slot_name(k, true).c_str(), &h) == GMR_OK && h == (gmr_handle_t)(COMM_GMR_CONSUMER_FIRST_HANDLE + 2 * k - 1));
        CHECK(gmr_describe(r, GMR_LOCAL, h, &d) == GMR_OK && d.type == GMR_F64 && !std::strcmp(d.unit, "W"));
        CHECK(d.range_enabled && d.min == 0 && d.max == 1000000 && d.write_mask == GMR_TRANSPORT);
    }
    gmr_versions_t v;
    CHECK(gmr_versions(r, &v) == GMR_OK && v.count == kCount + 2 * COMM_GMR_CONSUMER_SLOTS);
    gmr_destroy(r);
    // All or nothing: a slot taken by another entity registers none of the energy entities.
    r = gmr_create(32);
    gmr_descriptor_t other;
    std::memset(&other, 0, sizeof other);
    other.handle = COMM_GMR_CONSUMER_FIRST_HANDLE + 5;
    std::strcpy(other.name, "other.entity");
    std::strcpy(other.display_name, "other");
    std::strcpy(other.group, "other");
    std::strcpy(other.owner, "test");
    other.type = GMR_F64;
    other.read_mask = other.write_mask = GMR_LOCAL;
    gmr_handle_t h = 0;
    CHECK(gmr_register(r, &other, &h) == GMR_OK);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_CONFLICT);
    CHECK(gmr_find(r, GMR_LOCAL, "energy.pv_power", &h) == GMR_NOT_FOUND);
    CHECK(gmr_find(r, GMR_LOCAL, slot_name(1, false).c_str(), &h) == GMR_NOT_FOUND);
    gmr_destroy(r);
}

void consumers_follow_the_message() {
    static comm_settings_t st;
    CHECK(live(&st, kNetwork) == COMM_OK);
    gmr_t *r = energy_registry();
    st.config.registry = r;
    CommunicationAdapter a;
    CHECK(a.start(st.config, 0, true) == COMM_OK);
    a.on_mqtt_connection(0, true);
    for (int k = 1; k <= COMM_GMR_CONSUMER_SLOTS; k++)
        CHECK(quality(r, k, false, 0) == GMR_MISSING && quality(r, k, true, 0) == GMR_MISSING);

    // Each entry fills its slot in list order, in the same batch as every other value.
    CHECK(mq(a, 10, "test/energy", "{\"v\":1,\"pv_w\":100,\"consumers\":[{\"name\":\"Heat pump\",\"w\":1200},"
                                  "{\"name\":\"EV charger\",\"w\":null},{\"name\":\"Other\",\"w\":\"x\"},"
                                  "{\"name\":\"Sauna\",\"w\":0}]}"));
    CHECK(text_is(r, 1, 10, "Heat pump") && text_is(r, 2, 10, "EV charger") && text_is(r, 3, 10, "Other"));
    CHECK(text_is(r, 4, 10, "Sauna"));
    gmr_sample_t p = read(r, slot_name(1, true), 10);
    CHECK(p.quality == GMR_VALID && p.value.f64 == 1200 && p.received_ms == 10);
    p = read(r, slot_name(4, true), 10);
    CHECK(p.quality == GMR_VALID && p.value.f64 == 0);                    // zero is a reading
    CHECK(quality(r, 2, true, 10) == GMR_MISSING && quality(r, 3, true, 10) == GMR_INVALID);
    for (int k = 5; k <= COMM_GMR_CONSUMER_SLOTS; k++)
        CHECK(quality(r, k, false, 10) == GMR_MISSING && quality(r, k, true, 10) == GMR_MISSING);
    CHECK(read(r, "energy.pv_power", 10).received_ms == 10);

    // A shorter list empties the slots it no longer uses.
    CHECK(mq(a, 20, "test/energy", "{\"v\":1,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    CHECK(text_is(r, 1, 20, "Sauna") && quality(r, 2, false, 20) == GMR_MISSING && quality(r, 4, true, 20) == GMR_MISSING);
    // No list at all: every slot is missing.
    CHECK(mq(a, 30, "test/energy", "{\"v\":1,\"pv_w\":100}"));
    for (int k = 1; k <= COMM_GMR_CONSUMER_SLOTS; k++) CHECK(quality(r, k, false, 30) == GMR_MISSING);
    // An invalid list (here a repeated name) makes every slot invalid; the other values still count.
    CHECK(mq(a, 40, "test/energy", "{\"v\":1,\"pv_w\":100,\"consumers\":[{\"name\":\"A\",\"w\":1},{\"name\":\"A\",\"w\":2}]}"));
    for (int k = 1; k <= COMM_GMR_CONSUMER_SLOTS; k++)
        CHECK(quality(r, k, false, 40) == GMR_INVALID && quality(r, k, true, 40) == GMR_INVALID);
    CHECK(read(r, "energy.pv_power", 40).quality == GMR_VALID);
    // A rejected message: every slot invalid, never the old list.
    CHECK(mq(a, 50, "test/energy", "{\"v\":1,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    CHECK(!mq(a, 60, "test/energy", "{\"v\":1,\"unknown\":1}"));
    for (int k = 1; k <= COMM_GMR_CONSUMER_SLOTS; k++) CHECK(quality(r, k, false, 60) == GMR_INVALID);

    // Silence past the timeout and a lost connection make the list stale with everything else.
    CHECK(mq(a, 1000, "test/energy", "{\"v\":1,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    comm_live_data_t d;
    a.snapshot(31000, &d);
    CHECK(text_is(r, 1, 1000, "Sauna") && d.source == COMM_SOURCE_ALIVE);
    a.snapshot(31001, &d);
    CHECK(d.source == COMM_SOURCE_LOST && quality(r, 1, false, 31001) == GMR_STALE && quality(r, 1, true, 31001) == GMR_STALE);
    CHECK(mq(a, 32000, "test/energy", "{\"v\":1,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    CHECK(text_is(r, 1, 32000, "Sauna"));
    a.on_mqtt_connection(32100, false);
    CHECK(quality(r, 1, false, 32100) == GMR_STALE);
    CHECK(a.stop(33000));
    CHECK(quality(r, 1, true, 33000) == GMR_STALE);
    gmr_destroy(r);

    // The slots have one producer path: a named MQTT set (#70) cannot write them.
    r = energy_registry();
    st.config.registry = r;
    CommunicationAdapter n;
    CHECK(n.set_named_mqtt_prefix("site/hmi") == COMM_OK);
    CHECK(n.start(st.config, 0) == COMM_OK);
    n.on_mqtt_connection(0, true);
    CHECK(mq(n, 10, "test/energy", "{\"v\":1,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    CHECK(!mq(n, 20, "site/hmi/energy.consumer_1_power/set", "v1;7;5"));
    comm_mqtt_reply_t reply;
    CHECK(n.take_mqtt_reply(&reply) && std::string(reply.payload, reply.length) == "v1;7;err;denied");
    CHECK(read(r, slot_name(1, true), 20).value.f64 == 3000);
    n.stop(30);
    gmr_destroy(r);

    // A registry without the consumer slots still takes every other value.
    CHECK(live(&st, kNetwork) == COMM_OK);
    st.config.registry = fx_registry(&st.mapping);
    CommunicationAdapter b;
    CHECK(b.start(st.config, 0, true) == COMM_OK);
    b.on_mqtt_connection(0, true);
    CHECK(mq(b, 10, "test/energy", "{\"v\":1,\"pv_w\":100,\"consumers\":[{\"name\":\"Sauna\",\"w\":3000}]}"));
    CHECK(state(b, 10, "pv_power") == COMM_STATE_VALID && b.diagnostics(10).gmr_write_failures == 0);
    b.stop(20);
}

}  // namespace

int run_energy_live_cases(const comm_mapping_t *) {
    bad = 0;
    production_mapping_carries_every_message_field();
    settings();
    validation();
    subscription_plan();
    one_message_feeds_everything();
    consumer_entities();
    consumers_follow_the_message();
    return bad;
}
