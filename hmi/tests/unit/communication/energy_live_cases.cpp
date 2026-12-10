// The live energy update topic (#104): one MQTT message, smarthome.energy.update/1, feeds every
// production energy signal in one registry batch and proves the source alive.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "communication_mqtt_session.h"
#include "communication_settings.h"
#include "fixture_types.h"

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

}  // namespace

int run_energy_live_cases(const comm_mapping_t *) {
    bad = 0;
    production_mapping_carries_every_message_field();
    settings();
    validation();
    subscription_plan();
    one_message_feeds_everything();
    return bad;
}
