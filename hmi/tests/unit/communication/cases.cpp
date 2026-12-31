// Transport-specific and boundary cases that have no cross-transport equivalent.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "communication_adapter.h"
#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "communication_rtu_framer.h"
#include "communication_settings.h"
#include "hmi_live_config.h"
#include "gmr_management.h"
#include "fixture_types.h"

extern "C" int bridge_consumer_ok(const comm_mapping_t *mapping);
using smarthome::CommunicationAdapter;
static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
static size_t seal(uint8_t *f, size_t n) { uint16_t c = crc16(f, n); f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8); return n; }
static size_t fc16(uint8_t *f, uint8_t slave, uint16_t addr, const uint16_t *r, int n) {
    size_t k = 0; f[k++] = slave; f[k++] = 16; f[k++] = addr >> 8; f[k++] = (uint8_t)addr;
    f[k++] = 0; f[k++] = (uint8_t)n; f[k++] = (uint8_t)(2 * n);
    for (int i = 0; i < n; i++) { f[k++] = r[i] >> 8; f[k++] = (uint8_t)r[i]; }
    return seal(f, k);
}
static size_t fc6(uint8_t *f, uint8_t slave, uint16_t addr, uint16_t v) {
    size_t k = 0; f[k++] = slave; f[k++] = 6; f[k++] = addr >> 8; f[k++] = (uint8_t)addr; f[k++] = v >> 8; f[k++] = (uint8_t)v;
    return seal(f, k);
}
static comm_signal_state_t st(CommunicationAdapter &a, uint64_t t, int idx, double *v = nullptr) {
    comm_live_data_t d; a.snapshot(t, &d); if (v) *v = d.signals[idx].value; return d.signals[idx].state;
}
static bool mq(CommunicationAdapter &a, uint64_t t, const char *topic, const char *p, bool retained = false) {
    return a.on_mqtt_message(t, topic, (const uint8_t *)p, std::strlen(p), retained);
}
static size_t rtu(CommunicationAdapter &a, uint64_t t, const uint8_t *f, size_t n) { uint8_t r[64]; return a.on_rtu_frame(t, f, n, r, sizeof r); }

static comm_config_t cfg(comm_transport_t t, const comm_mapping_t *m, uint32_t hb = 10000) { comm_config_t c = {t, m, hb, fx_registry(m)}; return c; }
static const uint16_t kGood[] = {1, 1, 15, 0, 3200, 65535, 64036, 1700, 0, 755, 1};

static void config_validation(const comm_mapping_t *m) {
    comm_transport_t t; CommunicationAdapter a;
    CHECK(comm_parse_transport("modbus_rtu", &t) == COMM_OK && t == COMM_TRANSPORT_MODBUS_RTU);
    CHECK(comm_parse_transport("mqtt", &t) == COMM_OK && t == COMM_TRANSPORT_MQTT);
    CHECK(comm_parse_transport("MQTT", &t) == COMM_ERR_TRANSPORT_NAME);
    CHECK(comm_parse_transport("auto", &t) == COMM_ERR_TRANSPORT_NAME);
    CHECK(comm_parse_transport(nullptr, &t) == COMM_ERR_TRANSPORT_NAME);
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, nullptr), 0) == COMM_ERR_NO_MAPPING && !a.running());
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m, 999), 0) == COMM_ERR_HEARTBEAT_TIMEOUT);
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m, 600001), 0) == COMM_ERR_HEARTBEAT_TIMEOUT);
    auto invalid_transport = cfg(COMM_TRANSPORT_MQTT, m);
    const unsigned raw_transport = 7;
    static_assert(sizeof invalid_transport.transport == sizeof raw_transport, "transport ABI");
    std::memcpy(&invalid_transport.transport, &raw_transport, sizeof raw_transport);
    CHECK(a.start(invalid_transport, 0) == COMM_ERR_TRANSPORT);
    comm_mapping_t bad_version = *m; bad_version.version = 2;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &bad_version), 0) == COMM_ERR_MAPPING_VERSION);
    // Production default is unassigned: it must not start on either transport.
    const comm_mapping_t *prod = comm_production_mapping();
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, prod), 0) == COMM_ERR_UNASSIGNED_RTU && !a.running());
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, prod), 0) == COMM_ERR_UNASSIGNED_MQTT && !a.running());
    // Unassigned fields of the *other* transport do not block the selected one.
    comm_mapping_t no_mqtt = *m; no_mqtt.mqtt_heartbeat_topic = nullptr;
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &no_mqtt), 0) == COMM_OK); a.stop(0);
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &no_mqtt), 0) == COMM_ERR_UNASSIGNED_MQTT);
    comm_mapping_t slave0 = *m; slave0.rtu_slave_address = 0;
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &slave0), 0) == COMM_ERR_UNASSIGNED_RTU);
    comm_mapping_t slave248 = *m; slave248.rtu_slave_address = 248;
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &slave248), 0) == COMM_ERR_UNASSIGNED_RTU);
    comm_mapping_t zero_signals = *m; zero_signals.signal_count = 0;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &zero_signals), 0) == COMM_ERR_SIGNAL_COUNT);
    comm_mapping_t too_many = *m; too_many.signal_count = COMM_MAX_SIGNALS + 1;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &too_many), 0) == COMM_ERR_SIGNAL_COUNT);

    comm_signal_def_t s[4]; std::memcpy(s, m->signals, sizeof s);
    comm_mapping_t mm = *m; mm.signals = s;
    s[1].id = s[0].id;               CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_DUPLICATE_ID);
    std::memcpy(s, m->signals, sizeof s); s[1].id = "";   CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_SIGNAL_ID);
    std::memcpy(s, m->signals, sizeof s); s[0].decimals = 7; CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_DECIMALS);
    std::memcpy(s, m->signals, sizeof s); s[0].min = 5; s[0].max = 4; CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_RANGE);
    std::memcpy(s, m->signals, sizeof s); s[0].min = NAN; CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_RANGE);
    std::memcpy(s, m->signals, sizeof s); s[2].validity_bit = 1; CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_VALIDITY_BIT);
    std::memcpy(s, m->signals, sizeof s); s[0].validity_bit = 16; CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_VALIDITY_BIT);
    std::memcpy(s, m->signals, sizeof s); s[1].reg_offset = 4;   // overlaps pv (3..4)
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &mm), 0) == COMM_ERR_LAYOUT);
    std::memcpy(s, m->signals, sizeof s); s[0].reg_offset = 2;   // collides with the header
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &mm), 0) == COMM_ERR_LAYOUT);
    std::memcpy(s, m->signals, sizeof s); s[3].reg_offset = 10;  // collides with the commit register
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &mm), 0) == COMM_ERR_LAYOUT);
    std::memcpy(s, m->signals, sizeof s); s[2].reg_offset = 10;  // 32-bit signal runs past the commit register
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &mm), 0) == COMM_ERR_LAYOUT);
    std::memcpy(s, m->signals, sizeof s); s[0].mqtt_topic = nullptr;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_UNASSIGNED_MQTT);
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &mm), 0) == COMM_OK); a.stop(0);
    std::memcpy(s, m->signals, sizeof s); s[0].type = COMM_SIGNAL_BOOL; s[0].decimals = 1;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_DECIMALS);
    CHECK(!a.running());
}

static void only_selected_transport_exists(const comm_mapping_t *m) {
    CommunicationAdapter r, q;
    CHECK(r.start(cfg(COMM_TRANSPORT_MODBUS_RTU, m), 0) == COMM_OK);
    comm_diagnostics_t d = r.diagnostics(0);
    CHECK(d.rtu_initialized && !d.mqtt_initialized && d.transport == COMM_TRANSPORT_MODBUS_RTU);
    // MQTT input on an RTU adapter changes nothing.
    CHECK(!mq(r, 10, "test/telemetry/heartbeat", "1"));
    CHECK(!mq(r, 10, "test/telemetry/pv_power", "3200"));
    r.on_mqtt_connection(10, true);
    comm_live_data_t live; r.snapshot(10, &live);
    CHECK(live.source == COMM_SOURCE_NO_DATA && live.generation == 0 && live.signals[0].state == COMM_STATE_MISSING);
    d = r.diagnostics(10);
    CHECK(d.inactive_input_rejected == 3 && !d.mqtt_initialized && d.heartbeat_age_ms == UINT32_MAX);

    CHECK(q.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK);
    d = q.diagnostics(0);
    CHECK(!d.rtu_initialized && d.mqtt_initialized);
    uint8_t f[64]; size_t n = fc16(f, 17, 100, kGood, 11);
    CHECK(rtu(q, 10, f, n) == 0);
    q.snapshot(10, &live);
    CHECK(live.source == COMM_SOURCE_NO_DATA && live.generation == 0);
    CHECK(q.diagnostics(10).inactive_input_rejected == 1);
    // Calls on a stopped adapter do nothing either.
    q.stop(0); CHECK(!q.running() && !mq(q, 11, "test/telemetry/heartbeat", "1") && rtu(q, 11, f, n) == 0);
    q.snapshot(11, &live); CHECK(live.count == 0 && live.source == COMM_SOURCE_NO_DATA);
}

static void rtu_coherence_and_framing(const comm_mapping_t *m) {
    CommunicationAdapter a; uint8_t f[64], r[64];
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, m), 0) == COMM_OK);
    // First commit needs every register written once: a lone commit is incomplete.
    size_t n = fc6(f, 17, 100, 1); CHECK(a.on_rtu_frame(5, f, n, r, sizeof r) == 8);
    n = fc6(f, 17, 110, 1);        CHECK(a.on_rtu_frame(5, f, n, r, sizeof r) == 8);
    CHECK(st(a, 5, 0) == COMM_STATE_MISSING && a.diagnostics(5).rtu_incoherent_commits == 1);
    // Full bank, then commit mismatch: begin=2, data new, commit still 1 -> live stays at update 1.
    n = fc16(f, 17, 100, kGood, 11); CHECK(a.on_rtu_frame(10, f, n, r, sizeof r) == 8);
    double v; CHECK(st(a, 10, 0, &v) == COMM_STATE_VALID && v == 3200);
    uint16_t torn[] = {2, 2, 15, 0, 9999, 65535, 64036, 1700, 0, 755, 1};
    n = fc16(f, 17, 100, torn, 11); CHECK(a.on_rtu_frame(20, f, n, r, sizeof r) == 8);
    CHECK(st(a, 20, 0, &v) == COMM_STATE_VALID && v == 3200);                 // update 2 never committed
    CHECK(a.diagnostics(20).rtu_incoherent_commits == 2);
    n = fc6(f, 17, 110, 2); CHECK(a.on_rtu_frame(30, f, n, r, sizeof r) == 8);   // now the commit arrives
    CHECK(st(a, 30, 0, &v) == COMM_STATE_VALID && v == 9999);
    // Replaying the same sequence refreshes nothing and is counted.
    comm_live_data_t d1, d2; a.snapshot(30, &d1);
    n = fc6(f, 17, 110, 2); CHECK(a.on_rtu_frame(40, f, n, r, sizeof r) == 8);
    a.snapshot(40, &d2); CHECK(d1.generation == d2.generation && a.diagnostics(40).rtu_duplicate_commits == 1);
    // Zero is never a valid sequence number.
    uint16_t zero_seq[] = {0, 3, 15, 0, 1, 0, 1, 1, 0, 1, 0};
    n = fc16(f, 17, 100, zero_seq, 11); a.on_rtu_frame(50, f, n, r, sizeof r);
    CHECK(st(a, 50, 0, &v) == COMM_STATE_VALID && v == 9999);
    // A repeated heartbeat value is not a heartbeat.
    n = fc6(f, 17, 101, 4); a.on_rtu_frame(60, f, n, r, sizeof r);          // 3 -> 4: a real heartbeat
    CHECK(a.diagnostics(61).heartbeat_age_ms == 1 && a.diagnostics(61).heartbeat_repeats == 0);
    n = fc6(f, 17, 101, 4); a.on_rtu_frame(70, f, n, r, sizeof r);          // same value again: not a heartbeat
    CHECK(a.diagnostics(71).heartbeat_age_ms == 11 && a.diagnostics(71).heartbeat_repeats == 1);

    // Framing and addressing.
    CommunicationAdapter b; CHECK(b.start(cfg(COMM_TRANSPORT_MODBUS_RTU, m), 0) == COMM_OK);
    n = fc16(f, 17, 100, kGood, 11); f[5] ^= 0x01;                           // corrupt a byte: CRC fails
    CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 0 && b.diagnostics(1).rtu_crc_errors == 1);
    n = fc16(f, 18, 100, kGood, 11); CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 0 && b.diagnostics(1).rtu_other_slave == 1);
    n = fc16(f, 0, 100, kGood, 11);  CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 0);   // broadcast is ignored
    CHECK(b.on_rtu_frame(1, f, 3, r, sizeof r) == 0 && b.diagnostics(1).rtu_bad_frames == 1);
    n = fc16(f, 17, 100, kGood, 11); CHECK(b.on_rtu_frame(1, f, n, r, 4) == 0);          // no room for the response
    size_t k = 0; f[k++] = 17; f[k++] = 3; f[k++] = 0; f[k++] = 100; f[k++] = 0; f[k++] = 1; k = seal(f, k);
    CHECK(b.on_rtu_frame(1, f, k, r, sizeof r) == 5 && r[1] == 0x83 && r[2] == 0x02);    // reads are served for registry-mapped entities only; the bank window holds none
    n = fc6(f, 17, 111, 1); CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 5 && r[1] == 0x86 && r[2] == 0x02);
    n = fc6(f, 17, 99, 1);  CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 5 && r[2] == 0x02);
    n = fc16(f, 17, 105, kGood, 11); CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 5 && r[1] == 0x90 && r[2] == 0x02); // runs past the bank
    CHECK(st(b, 1, 0) == COMM_STATE_MISSING && b.diagnostics(1).updates_accepted == 0);
    n = fc16(f, 17, 100, kGood, 11); f[6] = 21;                                         // byte count != 2*qty
    uint16_t c = crc16(f, n - 2); f[n - 2] = (uint8_t)c; f[n - 1] = (uint8_t)(c >> 8);
    CHECK(b.on_rtu_frame(1, f, n, r, sizeof r) == 5 && r[2] == 0x03);
    CHECK(b.diagnostics(1).rtu_exceptions == 5);
    // A good frame is answered with the standard echo.
    n = fc16(f, 17, 100, kGood, 11);
    CHECK(b.on_rtu_frame(2, f, n, r, sizeof r) == 8 && r[0] == 17 && r[1] == 16 && r[5] == 11 && crc16(r, 8) == 0);
}

static void mqtt_boundaries(const comm_mapping_t *m) {
    CommunicationAdapter a; double v;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK);
    a.on_mqtt_connection(0, true);
    CHECK(mq(a, 100, "test/telemetry/heartbeat", "1"));
    CHECK(mq(a, 100, "test/telemetry/grid_power", "-1500"));
    CHECK(st(a, 100, 1, &v) == COMM_STATE_VALID && v == -1500);
    CHECK(!mq(a, 101, "test/telemetry/unknown", "5") && !mq(a, 101, "test/telemetry/grid_power/extra", "5") &&
          !mq(a, 101, "test/telemetry/grid_powe", "5") && !mq(a, 101, "", "5"));
    CHECK(a.diagnostics(101).mqtt_unknown_topic == 4);
    // Wrong payload type or shape invalidates that signal only.
    const char *bad_payloads[] = {"abc", "12abc", "1e3", "0x10", "--5", "5.", ".5", "1,5", " 5", "5 ", "+5", "NaN", "inf", "12.5"};
    for (const char *p : bad_payloads) {
        mq(a, 102, "test/telemetry/heartbeat", "2");
        CHECK(!mq(a, 102, "test/telemetry/pv_power", p));
        CHECK(st(a, 102, 0) == COMM_STATE_INVALID);
        CHECK(st(a, 102, 1, &v) == COMM_STATE_VALID && v == -1500);
        CHECK(mq(a, 102, "test/telemetry/pv_power", "10"));       // recovers on the next good value
    }
    CHECK(a.diagnostics(102).mqtt_bad_payload == sizeof bad_payloads / sizeof *bad_payloads);
    CHECK(!a.on_mqtt_message(103, "test/telemetry/pv_power", nullptr, 3, false));       // null payload with length
    CHECK(st(a, 103, 0) == COMM_STATE_INVALID);
    CHECK(mq(a, 103, "test/telemetry/pv_power", ""));                                  // empty payload = missing
    CHECK(st(a, 103, 0) == COMM_STATE_MISSING);
    CHECK(mq(a, 103, "test/telemetry/pv_power", "3200.00") && st(a, 103, 0, &v) == COMM_STATE_VALID && v == 3200);
    CHECK(!mq(a, 103, "test/telemetry/pv_power", "99999999999999999999") && st(a, 103, 0) == COMM_STATE_INVALID);
    CHECK(mq(a, 103, "test/telemetry/tank_level_pct", "75.50") && st(a, 103, 3, &v) == COMM_STATE_VALID && v == 75.5);
    CHECK(!mq(a, 103, "test/telemetry/tank_level_pct", "75.55") && st(a, 103, 3) == COMM_STATE_INVALID);   // finer than the mapping
    CHECK(mq(a, 103, "test/telemetry/pv_power", "-0") && st(a, 103, 0, &v) == COMM_STATE_VALID && v == 0);
    // Heartbeat payload must be an unsigned counter; garbage is not a heartbeat.
    CommunicationAdapter h; CHECK(h.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK);
    h.on_mqtt_connection(0, true);
    CHECK(!mq(h, 5, "test/telemetry/heartbeat", "alive") && h.diagnostics(5).heartbeat_age_ms == UINT32_MAX);
    CHECK(!mq(h, 5, "test/telemetry/heartbeat", "") && !mq(h, 5, "test/telemetry/heartbeat", "-1"));
    CHECK(mq(h, 5, "test/telemetry/heartbeat", "7") && mq(h, 6, "test/telemetry/heartbeat", "7"));
    CHECK(h.diagnostics(6).heartbeat_repeats == 1 && h.diagnostics(6).heartbeat_age_ms == 1);
}

static void mqtt_liveness_without_heartbeat(const comm_mapping_t *m) {
    // The heartbeat topic is required outside live mode, and live telemetry has no per-signal topics at all:
    // it receives the one energy update topic (#104, energy_live_cases.cpp).
    comm_mapping_t mm = *m; mm.mqtt_heartbeat_topic = nullptr;
    CommunicationAdapter a;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_ERR_UNASSIGNED_MQTT);
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0, true) == COMM_ERR_SETTING);
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m), 0, true) == COMM_ERR_SETTING);
}

static void mqtt_retained_and_connection(const comm_mapping_t *m) {
    CommunicationAdapter a; double v;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK);
    a.on_mqtt_connection(0, true);
    // Retained messages replayed by the broker on (re)connect are never fresh data.
    CHECK(!mq(a, 10, "test/telemetry/heartbeat", "1", true));
    CHECK(!mq(a, 10, "test/telemetry/pv_power", "3200", true));
    comm_live_data_t d; a.snapshot(10, &d);
    CHECK(d.source == COMM_SOURCE_NO_DATA && d.signals[0].state == COMM_STATE_MISSING && d.generation == 0);
    CHECK(a.diagnostics(10).mqtt_retained_ignored == 2);
    CHECK(mq(a, 20, "test/telemetry/heartbeat", "1") && mq(a, 20, "test/telemetry/pv_power", "3200"));
    CHECK(mq(a, 20, "test/telemetry/grid_power", "-100"));
    CHECK(st(a, 20, 0, &v) == COMM_STATE_VALID && v == 3200);
    // Losing the session makes everything stale at once, without waiting for the heartbeat timeout.
    a.on_mqtt_connection(30, false);
    CHECK(st(a, 30, 0) == COMM_STATE_STALE && !a.diagnostics(30).connected);
    a.snapshot(30, &d); CHECK(d.source == COMM_SOURCE_LOST);
    // Reconnect with a retained replay (old heartbeat and old value): still nothing fresh.
    a.on_mqtt_connection(40, true);
    CHECK(!mq(a, 40, "test/telemetry/heartbeat", "2", true) && !mq(a, 40, "test/telemetry/pv_power", "3200", true));
    CHECK(st(a, 40, 0) == COMM_STATE_STALE);
    // A value that arrives before the source is confirmed alive is not shown yet ...
    CHECK(mq(a, 45, "test/telemetry/pv_power", "3250") && st(a, 45, 0) == COMM_STATE_STALE);
    // ... a live heartbeat confirms it, but does not revive anything that was not re-sent.
    CHECK(mq(a, 50, "test/telemetry/heartbeat", "2") && st(a, 50, 0, &v) == COMM_STATE_VALID && v == 3250);
    CHECK(st(a, 50, 1) == COMM_STATE_STALE);   // grid was not refreshed after the loss
    CHECK(mq(a, 51, "test/telemetry/pv_power", "3300") && st(a, 51, 0, &v) == COMM_STATE_VALID && v == 3300);
}

static void max_age(const comm_mapping_t *m) {
    comm_signal_def_t s[4]; std::memcpy(s, m->signals, sizeof s); s[0].max_age_ms = 5000;
    comm_mapping_t mm = *m; mm.signals = s; CommunicationAdapter a; double v;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, &mm), 0) == COMM_OK);
    a.on_mqtt_connection(0, true);
    CHECK(mq(a, 1000, "test/telemetry/heartbeat", "1") && mq(a, 1000, "test/telemetry/pv_power", "100") && mq(a, 1000, "test/telemetry/grid_power", "5"));
    CHECK(mq(a, 5000, "test/telemetry/heartbeat", "2"));
    CHECK(st(a, 6000, 0, &v) == COMM_STATE_VALID && v == 100);   // age 5000 is still fresh
    CHECK(mq(a, 7000, "test/telemetry/heartbeat", "3"));
    CHECK(mq(a, 8000, "test/telemetry/heartbeat", "4"));
    CHECK(st(a, 8000, 0) == COMM_STATE_STALE && st(a, 8000, 1) == COMM_STATE_VALID);   // only the signal with max_age expires
}

static void clock_wraparound(const comm_mapping_t *m) {
    // The clock is 64 bit: crossing 2^32 ms (49.7 days) is an ordinary step, not a wrap.
    CommunicationAdapter a; double v; const uint64_t t0 = 0xFFFFFFF0ull;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m), t0) == COMM_OK);
    a.on_mqtt_connection(t0, true);
    CHECK(mq(a, t0, "test/telemetry/heartbeat", "1") && mq(a, t0, "test/telemetry/pv_power", "10"));
    CHECK(st(a, t0 + 0x20, 0, &v) == COMM_STATE_VALID && v == 10);      // wrapped, 32 ms later
    CHECK(st(a, t0 + 0x20 + 5000, 0, &v) == COMM_STATE_VALID && v == 10);   // 5 s later, past 2^32
    CHECK(st(a, t0 + 10001 + 0x10, 0) == COMM_STATE_STALE);
}


static void rtu_full_bank_per_sequence(const comm_mapping_t *m) {
    uint8_t f[96], r[64]; double v; size_t n;
    auto bank = [](uint16_t seq, uint16_t hb, uint16_t pv, uint16_t* out) {
        const uint16_t w[] = {seq, hb, 15, 0, pv, 65535, 64036, 1700, 0, 755, seq};
        for (int i = 0; i < 11; i++) out[i] = w[i];
    };
    uint16_t b[11];
    // (1) Partial transaction after a good update: begin, ONE word of a 32-bit signal, commit.
    CommunicationAdapter a; CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, m), 0) == COMM_OK);
    bank(1, 1, 3200, b); n = fc16(f, 17, 100, b, 11); CHECK(a.on_rtu_frame(10, f, n, r, sizeof r) == 8);
    comm_live_data_t g0; a.snapshot(10, &g0);
    n = fc6(f, 17, 100, 2); a.on_rtu_frame(11, f, n, r, sizeof r);
    n = fc6(f, 17, 103, 9); a.on_rtu_frame(11, f, n, r, sizeof r);
    n = fc6(f, 17, 110, 2); a.on_rtu_frame(11, f, n, r, sizeof r);
    comm_live_data_t g1; a.snapshot(11, &g1);
    CHECK(g1.generation == g0.generation && st(a, 11, 0, &v) == COMM_STATE_VALID && v == 3200);
    CHECK(a.diagnostics(11).rtu_incoherent_commits == 1);
    // (2) begin + commit alone never re-reports the old values.
    n = fc6(f, 17, 100, 3); a.on_rtu_frame(12, f, n, r, sizeof r);
    n = fc6(f, 17, 110, 3); a.on_rtu_frame(12, f, n, r, sizeof r);
    a.snapshot(12, &g1); CHECK(g1.generation == g0.generation && a.diagnostics(12).rtu_incoherent_commits == 2);
    // (3) Data written BEFORE its begin belongs to no transaction.
    n = fc16(f, 17, 102, b + 2, 8); a.on_rtu_frame(13, f, n, r, sizeof r);      // registers 2..9
    n = fc6(f, 17, 100, 4); a.on_rtu_frame(13, f, n, r, sizeof r);
    n = fc6(f, 17, 110, 4); a.on_rtu_frame(13, f, n, r, sizeof r);
    a.snapshot(13, &g1); CHECK(g1.generation == g0.generation && a.diagnostics(13).rtu_incoherent_commits == 3);
    // A complete, in-order transaction is accepted.
    bank(5, 2, 4000, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(14, f, n, r, sizeof r);
    CHECK(st(a, 14, 0, &v) == COMM_STATE_VALID && v == 4000);

    // (4) Sequence policy: only newer sequences (16-bit serial arithmetic, 0 is never valid).
    bank(10, 3, 1000, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(15, f, n, r, sizeof r);
    CHECK(st(a, 15, 0, &v) == COMM_STATE_VALID && v == 1000);
    bank(9, 4, 2000, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(16, f, n, r, sizeof r);   // delayed older sequence
    CHECK(st(a, 16, 0, &v) == COMM_STATE_VALID && v == 1000 && a.diagnostics(16).rtu_old_sequences == 1);
    // Serial arithmetic: a jump of less than half the range is "newer", wrapping past 65535 skips 0.
    bank(30000, 5, 2900, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(17, f, n, r, sizeof r);
    bank(60000, 6, 2950, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(17, f, n, r, sizeof r);
    bank(65535, 7, 3000, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(17, f, n, r, sizeof r);
    CHECK(st(a, 17, 0, &v) == COMM_STATE_VALID && v == 3000);
    bank(1, 8, 3100, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(18, f, n, r, sizeof r);
    CHECK(st(a, 18, 0, &v) == COMM_STATE_VALID && v == 3100);
    bank(40000, 9, 1, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(19, f, n, r, sizeof r);   // 39999 ahead: more than half the range
    CHECK(st(a, 19, 0, &v) == COMM_STATE_VALID && v == 3100 && a.diagnostics(19).rtu_old_sequences == 2);

    // (5) After a source loss a heartbeat plus begin/commit cannot resurrect the old shadow ...
    n = fc6(f, 17, 101, 40); a.on_rtu_frame(30000, f, n, r, sizeof r);
    n = fc6(f, 17, 100, 2); a.on_rtu_frame(30000, f, n, r, sizeof r);
    n = fc6(f, 17, 110, 2); a.on_rtu_frame(30000, f, n, r, sizeof r);
    a.snapshot(30000, &g1);
    CHECK(g1.source == COMM_SOURCE_ALIVE && g1.signals[0].state == COMM_STATE_STALE && g1.generation > g0.generation);   // the loss is visible in the registry
    // ... but a full bank does, even with a sequence number lower than before the outage (producer restart).
    bank(65000, 41, 2500, b); n = fc16(f, 17, 100, b, 11); a.on_rtu_frame(30001, f, n, r, sizeof r);
    CHECK(st(a, 30001, 0, &v) == COMM_STATE_VALID && v == 2500);
}

static void expiry_without_snapshot(const comm_mapping_t *m) {
    // Expiry is applied before ingesting input, so no snapshot is needed to notice an outage.
    CommunicationAdapter q; double v; uint8_t one = '2'; const char *hb = "test/telemetry/heartbeat";
    CHECK(q.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK); q.on_mqtt_connection(0, true);
    CHECK(mq(q, 1000, hb, "1") && mq(q, 1000, "test/telemetry/pv_power", "3200"));
    CHECK(q.on_mqtt_message(12001, hb, &one, 1, false));
    comm_live_data_t d; q.snapshot(12001, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE && d.signals[0].state == COMM_STATE_STALE);
    CHECK(mq(q, 12002, "test/telemetry/pv_power", "3300") && st(q, 12002, 0, &v) == COMM_STATE_VALID && v == 3300);

    // The same for a value that arrives after the outage, before any heartbeat: it is not fresh data
    // of the old session, but it is also not shown before liveness is confirmed.
    CommunicationAdapter a; uint8_t f[64], r[64];
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, m), 0) == COMM_OK);
    size_t n = fc16(f, 17, 100, kGood, 11); CHECK(a.on_rtu_frame(1000, f, n, r, sizeof r) == 8);
    uint16_t next[] = {2, 2, 15, 0, 3300, 65535, 64036, 1700, 0, 755, 2};
    n = fc16(f, 17, 100, next, 11); CHECK(a.on_rtu_frame(12001, f, n, r, sizeof r) == 8);   // first frame after the outage
    a.snapshot(12001, &d); CHECK(d.source == COMM_SOURCE_ALIVE && d.signals[0].state == COMM_STATE_VALID && d.signals[0].value == 3300);
}

static void mqtt_session_guard(const comm_mapping_t *m) {
    CommunicationAdapter a;
    CHECK(a.start(cfg(COMM_TRANSPORT_MQTT, m), 0) == COMM_OK);
    // Before any session event there is no session: delayed or premature callbacks are not input.
    CHECK(!mq(a, 5, "test/telemetry/heartbeat", "1") && !mq(a, 5, "test/telemetry/pv_power", "10"));
    comm_live_data_t d; a.snapshot(5, &d);
    CHECK(d.source == COMM_SOURCE_NO_DATA && d.generation == 0 && a.diagnostics(5).mqtt_dropped_disconnected == 2);
    a.on_mqtt_connection(10, true);
    CHECK(mq(a, 20, "test/telemetry/heartbeat", "1") && mq(a, 20, "test/telemetry/pv_power", "10"));
    CHECK(st(a, 20, 0) == COMM_STATE_VALID);
    a.on_mqtt_connection(30, false);
    // A late callback from the closed session must not restore liveness or freshness.
    CHECK(!mq(a, 31, "test/telemetry/heartbeat", "2") && !mq(a, 31, "test/telemetry/pv_power", "11"));
    a.snapshot(31, &d);
    CHECK(d.source == COMM_SOURCE_LOST && d.signals[0].state == COMM_STATE_STALE && a.diagnostics(31).mqtt_dropped_disconnected == 4);
    a.on_mqtt_connection(40, true);
    CHECK(mq(a, 41, "test/telemetry/heartbeat", "3") && mq(a, 41, "test/telemetry/pv_power", "12") && st(a, 41, 0) == COMM_STATE_VALID);
}

static void c_bridge(const comm_mapping_t *m) {
    comm_config_t c = cfg(COMM_TRANSPORT_MQTT, m);
    CHECK(!comm_adapter_running() && comm_adapter_start(&c, 0) == COMM_OK && comm_adapter_running());
    CHECK(comm_adapter_start(&c, 0) == COMM_OK);   // restart is allowed and clears data
    comm_adapter_on_mqtt_connection(0, true);
    const char *t = "test/telemetry/heartbeat"; const uint8_t one = '1';
    CHECK(comm_adapter_on_mqtt_message(1, t, &one, 1, false));
    comm_live_data_t d; comm_adapter_snapshot(1, &d); CHECK(d.source == COMM_SOURCE_ALIVE && d.count == 4);
    comm_diagnostics_t dg; comm_adapter_diagnostics(1, &dg); CHECK(dg.mqtt_initialized && !dg.rtu_initialized);
    CHECK(comm_adapter_start(nullptr, 0) == COMM_ERR_NO_MAPPING && !comm_adapter_running());
    comm_adapter_stop(0);
    CHECK(comm_adapter_set_rtu_manifest_mailbox_base(-2) == COMM_ERR_SETTING);
    CHECK(comm_adapter_set_rtu_manifest_mailbox_base(65536) == COMM_ERR_SETTING);
    CHECK(comm_adapter_set_rtu_manifest_mailbox_base(65535) == COMM_OK);
    comm_config_t rtu = cfg(COMM_TRANSPORT_MODBUS_RTU, m);
    CHECK(comm_adapter_start(&rtu, 0) == COMM_ERR_LAYOUT && !comm_adapter_running());
    CHECK(comm_adapter_set_rtu_manifest_mailbox_base(3000) == COMM_OK);
    CHECK(comm_adapter_start(&rtu, 0) == COMM_OK && comm_adapter_running());
    // Configured address alone is not authority; management reads stay unavailable.
    uint8_t request[] = {17, 3, 0x0b, 0xea, 0, 1, 0, 0};
    const uint16_t crc = crc16(request, 6);
    request[6] = (uint8_t)crc; request[7] = (uint8_t)(crc >> 8);
    uint8_t response[256];
    const size_t n = comm_adapter_on_rtu_frame(1, request, sizeof request, response, sizeof response);
    CHECK(n == 5 && response[1] == 0x83 && response[2] == 2);
    CHECK(comm_adapter_stop(2));
    CHECK(comm_adapter_set_rtu_manifest_mailbox_base(-1) == COMM_OK);
    CHECK(comm_adapter_set_manifest_test_mode(true) == COMM_OK);
    CHECK(comm_adapter_set_named_mqtt_prefix("test/management") == COMM_OK);
    CHECK(comm_adapter_set_manifest_active_revision(4));
    CHECK(!comm_adapter_set_manifest_active_revision(3));
    CHECK(comm_adapter_start(&c, 0) == COMM_OK);
    CHECK(comm_adapter_set_manifest_test_mode(false) == COMM_ERR_SETTING);
    comm_adapter_on_mqtt_connection(1, true);
    comm_manifest_job_t job{};
    CHECK(!comm_adapter_claim_manifest(1, &job));
    CHECK(!comm_adapter_claim_manifest(1, nullptr));
    CHECK(!comm_adapter_finish_manifest(1, &job, 0));
    CHECK(!comm_adapter_finish_manifest(1, nullptr, 0));
    // "a" is one byte, CRC32 e8b7be43; real manifest parsing is the owner's job.
    const char *steps[] = {"begin", "chunk", "commit"};
    const char *payloads[] = {"v1;1;5;1;e8b7be43", "v1;1;0;61", "v1;1"};
    for (int i = 0; i < 3; ++i) {
        char topic[96]; std::snprintf(topic, sizeof topic, "test/management/_mgmt/manifest/%s", steps[i]);
        CHECK(comm_adapter_on_mqtt_message(2 + i, topic, (const uint8_t *)payloads[i], std::strlen(payloads[i]), false));
        comm_mqtt_reply_t reply{}; CHECK(comm_adapter_take_mqtt_reply(&reply));
    }
    CHECK(comm_adapter_claim_manifest(6, &job));
    CHECK(job.length == 1 && job.data && job.data[0] == 'a' && job.revision == 5 && job.principal != 0);
    CHECK(comm_adapter_finish_manifest(7, &job, 0));
    CHECK(!comm_adapter_finish_manifest(8, &job, 0));
    CHECK(comm_adapter_stop(9));
    CHECK(comm_adapter_set_manifest_test_mode(false) == COMM_OK);
    CHECK(comm_adapter_set_named_mqtt_prefix(nullptr) == COMM_OK);
    CHECK(bridge_consumer_ok(m) == 1);   // the same bridge, compiled as C99
    CHECK(std::strcmp(comm_error_name(COMM_ERR_UNASSIGNED_RTU), "unassigned_rtu") == 0);
}

static void energy_bank_round_trip() {
    comm_mapping_t m = *comm_production_mapping();
    // In-memory test endpoint only. Leave the actual site assignment unset.
    m.rtu_slave_address = 17;
    m.rtu_bank_base = 1000;
    CommunicationAdapter a;
    CHECK(FX_ENERGY_COUNT >= 3 && m.signal_count == 15 && m.rtu_commit_offset == 29);
    CHECK(a.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &m), 0) == COMM_OK);
    for (int i = 0; i < FX_ENERGY_COUNT; ++i) {
        const auto &bank = fx_energy[i];
        uint8_t frame[80], reply[32] = {};
        const size_t n = fc16(frame, 17, 1000, bank.words, 30);
        const uint64_t now = i + 1;
        CHECK(a.on_rtu_frame(now, frame, n, reply, sizeof reply) == 8);
        CHECK(std::memcmp(frame, reply, 6) == 0);
        for (int j = 0; j < 15; ++j) {
            double value = 0;
            const auto state = st(a, now, j, &value);
            const double expected = bank.expected[j];
            if (std::isnan(expected)) CHECK(state == COMM_STATE_MISSING);
            else CHECK(state == COMM_STATE_VALID && std::fabs(value - expected) < 1e-6);
        }
    }
    a.stop(FX_ENERGY_COUNT + 1);
}

static comm_kv_result_t panel_value(void *ctx, const char *key, char *out, size_t cap) {
    switch (hmi_live_link_get(static_cast<const hmi_live_link_t *>(ctx), key, out, cap)) {
    case HMI_LIVE_VALUE_OK: return COMM_KV_OK;
    case HMI_LIVE_VALUE_ABSENT: return COMM_KV_ABSENT;
    default: return COMM_KV_ERROR;
    }
}

static void panel_clock() {
    comm_mapping_t mapping = *comm_production_mapping();
    mapping.rtu_slave_address = 17;
    mapping.rtu_bank_base = 1000;
    CommunicationAdapter a;
    gmr_t *gr = gmr_create(32);
    CHECK(comm_gmr_bootstrap_energy(gr) == GMR_OK);
    const comm_config_t rt{COMM_TRANSPORT_MODBUS_RTU, &mapping, 30000, gr};
    uint8_t frame[80], reply[8]{};
    auto read = [&](uint64_t now) {
        comm_live_data_t live{};
        a.snapshot(now, &live);
        return comm_panel_utc_ms(live.panel_clock, now);
    };
    auto send = [&](uint64_t now, const uint16_t *words, int count=8, uint16_t address=100) {
        const size_t n = fc16(frame, 17, address, words, count);
        const size_t len = a.on_rtu_frame(now, frame, n, reply, sizeof reply);
        if (len == 8 && !std::memcmp(frame, reply, 6)) return 0;
        CHECK(len == 5 && reply[1] == 0x90);
        return (int)reply[2];
    };
    CHECK(a.start(rt, 0) == COMM_OK);
    CHECK(send(1, fx_utc) != 0 && !read(1)); // generic bank, no panel addresses
    a.stop(2);
    CHECK(a.start_live_rtu(rt, 3) == COMM_OK);
    CHECK(!read(4));
    CHECK(send(5, fx_utc, 7) == 2 && send(6, fx_utc, 8, 101) == 2);
    size_t n = fc6(frame, 17, 100, 1);
    CHECK(a.on_rtu_frame(7, frame, n, reply, sizeof reply) == 5 && reply[2] == 2);
    n = fc16(frame, 0, 100, fx_utc, 8);
    CHECK(!a.on_rtu_frame(8, frame, n, reply, sizeof reply));
    n = fc16(frame, 17, 100, fx_utc, 8);
    frame[8] ^= 1;
    CHECK(!a.on_rtu_frame(9, frame, n, reply, sizeof reply));
    uint16_t w[8];
    const uint16_t invalid[] = {2, 0, 0, 100, 0, 1000, 2001, 24};
    for (int i = 0; i < 8; ++i) {
        if (i == 4) continue; // all low words are valid with this high word
        std::memcpy(w, fx_utc, sizeof w);
        w[i] = invalid[i];
        CHECK(send(10 + i, w) == 3);
    }
    w[1] = w[7] = 0;
    CHECK(send(19, w) == 3);
    w[1] = w[7] = 23;
    w[3] = 65535;
    CHECK(send(20, w) == 3 && !read(20));
    constexpr int64_t base = 1798804800125LL;
    CHECK(send(1000, fx_utc) == 0 && read(1000) == base);
    CHECK(send(1001, fx_utc) == 3 && !a.source_alive(1001));
    auto offer = [&](uint64_t now, uint16_t seq, uint16_t seconds, uint16_t age=0) {
        std::memcpy(w, fx_utc, sizeof w);
        w[1] = w[7] = seq;
        w[4] += seconds;
        w[6] = age;
        return send(now, w);
    };
    CHECK(offer(2000, 23, 1) == 3 && offer(3000, 22, 2) == 3);
    CHECK(offer(31000, 24, 28, 2000) == 0 && read(31000) == base + 30000);
    CHECK(offer(61000, 25, 59, 950) == 0); // 50 ms behind, no backward step
    CHECK(read(61000) == base + 60000 && read(61051) == base + 60001);
    CHECK(offer(91000, 26, 900) == 3 && read(91000) == base + 89950);
    CHECK(offer(91001, 27, 901) == 3);
    CHECK(offer(121000, 28, 800) == 3); // inconsistent second sample
    CHECK(offer(151000, 29, 830) == 0 && read(151000) == base + 830000);
    CHECK(read(3751000) == base + 4430000); // an hour without a controller
    CHECK(offer(3751000, 65535, 4430) == 0 && offer(3781000, 1, 4460) == 0);
    const auto d = a.diagnostics(3781000);
    CHECK(!d.heartbeats && !d.updates_accepted && !a.source_alive(3781000));
    CHECK(!comm_panel_utc_ms({10, base, 0}, 9));
    CHECK(!comm_panel_utc_ms({10, base, 0}, UINT64_MAX));
    n = fc16(frame, 17, 1000, fx_energy[0].words, 30);
    CHECK(a.on_rtu_frame(3781001, frame, n, reply, sizeof reply) == 8);
    CHECK(a.source_alive(3781002));
    CHECK(offer(3811000, 2, 4490) == 0);
    CHECK(!a.source_alive(3811003) && read(3811003) == base + 4490003);
    a.stop(3811004);
    CHECK(!read(3811005));
    mapping.rtu_commit_offset = 121;
    CHECK(a.start_live_rtu(rt, 3811006) == COMM_OK);
    CHECK(!read(3811007) && send(3811008, fx_utc) == 0 && read(3811008) == base);
    CHECK(offer(3841008, 24, 20) == 3 && read(3841008) == base + 30000);
    CHECK(offer(3871008, 25, 50) == 0 && read(3871008) == base + 50000);
    a.stop(3871009);
    mapping.rtu_commit_offset = 29;
    mapping.mqtt_energy_topic = "test/energy";
    const comm_config_t mq{COMM_TRANSPORT_MQTT, &mapping, 30000, gr};
    CHECK(a.start(mq, 3871010, true) == COMM_OK);
    n = fc16(frame, 17, 100, fx_utc, 8);
    CHECK(!read(3871011) && !a.on_rtu_frame(3871012, frame, n, reply, sizeof reply));
    a.stop(3871013);

    // The last word of the clock cannot already belong to a mapped entity.
    gmr_descriptor_t mapped{};
    std::strcpy(mapped.name, "test.occupied");
    std::strcpy(mapped.group, "test");
    std::strcpy(mapped.owner, "test");
    mapped.type = GMR_F64;
    mapped.read_mask = mapped.write_mask = GMR_LOCAL | GMR_TRANSPORT;
    mapped.modbus_mapped = true;
    mapped.modbus_address = 107;
    mapped.modbus_words = 1;
    mapped.wire_type = GMR_WIRE_U16;
    gmr_handle_t handle;
    CHECK(gmr_register(gr, &mapped, &handle) == GMR_OK);
    mapping.mqtt_energy_topic = nullptr;
    CHECK(a.start_live_rtu(rt, 3871014) == COMM_ERR_LAYOUT);
    a.stop(3871015);
    gmr_destroy(gr);
}

static void energy_v2_parity() {
    comm_mapping_t r = *comm_production_mapping(), m = r;
    r.rtu_slave_address = 17;
    r.rtu_bank_base = 1000;
    r.rtu_commit_offset = 121;
    m.mqtt_energy_topic = "test/energy";
    gmr_t *gr = gmr_create(32), *gm = gmr_create(32);
    CHECK(comm_gmr_bootstrap_energy(gr) == GMR_OK && comm_gmr_bootstrap_energy(gm) == GMR_OK);
    CommunicationAdapter ar, am;
    const comm_config_t rt = {COMM_TRANSPORT_MODBUS_RTU, &r, 30000, gr};
    const comm_config_t mq_config = {COMM_TRANSPORT_MQTT, &m, 30000, gm};
    r.rtu_bank_base = 1001;
    CHECK(ar.start(rt, 0) == COMM_ERR_LAYOUT);
    r.rtu_bank_base = 1000;
    comm_signal_def_t altered[15];
    std::memcpy(altered, r.signals, sizeof altered);
    altered[0].reg_offset++;
    r.signals = altered;
    CHECK(ar.start(rt, 0) == COMM_ERR_LAYOUT);
    r.signals = m.signals;
    CHECK(ar.start(cfg(COMM_TRANSPORT_MODBUS_RTU, &r), 0) == COMM_ERR_GMR); // no consumer slots
    CHECK(ar.set_rtu_directory_base(1100) == COMM_OK);
    CHECK(ar.start(rt, 0) == COMM_ERR_LAYOUT);
    CHECK(ar.set_rtu_directory_base(-1) == COMM_OK);
    // Exercise the same selector, settings loader and telemetry-only entry as the panel.
    hmi_live_link_t profile{1, 17, 4, 1, 1};
    comm_settings_t panel{};
    CHECK(comm_settings_load_live(&panel, panel_value, &profile) == COMM_OK);
    CHECK(panel.mapping.rtu_commit_offset == 29);
    profile.energy_version = 2;
    CHECK(comm_settings_load_live(&panel, panel_value, &profile) == COMM_OK);
    CHECK(panel.mapping.rtu_commit_offset == 121);
    panel.config.registry = gr;
    CHECK(ar.start_live_rtu(panel.config, 0) == COMM_OK);
    if (!ar.running()) { gmr_destroy(gr); gmr_destroy(gm); return; }
    CHECK(am.start(mq_config, 0, true) == COMM_OK);
    am.on_mqtt_connection(0, true);
    uint64_t now = 0;
    auto send = [&](const uint16_t *words, int count=122) {
        uint8_t frame[256], reply[32] = {};
        const size_t n = fc16(frame, 17, 1000, words, count);
        comm_rtu_framer_t framer;
        comm_rtu_framer_init(&framer);
        const uint8_t *adu = nullptr;
        size_t length = 0;
        for (size_t pos = 0; pos < n; pos += 128)
            comm_rtu_framer_push(&framer, frame + pos, n - pos < 128 ? n - pos : 128);
        CHECK(comm_rtu_framer_boundary(&framer, &adu, &length) && length == n);
        const size_t len = ar.on_rtu_frame(now, adu, length, reply, sizeof reply);
        if (len == 8 && !std::memcmp(frame, reply, 6)) return 0;
        CHECK(len == 5 && reply[1] == (16 | 0x80));
        return (int)reply[2];
    };
    auto compare = [&]() {
        for (int h = 1; h <= 31; ++h) {
            gmr_sample_t a{}, b{};
            CHECK(gmr_read(gm, GMR_LOCAL, h, now, &a) == GMR_OK);
            CHECK(gmr_read(gr, GMR_LOCAL, h, now, &b) == GMR_OK);
            CHECK(a.quality == b.quality && a.type == b.type && a.received_ms == b.received_ms);
            if (a.quality != GMR_VALID || a.type != b.type) continue;
            if (a.type == GMR_TEXT) CHECK(!std::strcmp(a.value.text, b.value.text));
            else CHECK(std::fabs(a.value.f64 - b.value.f64) < 1e-6);
        }
    };
    auto generation = [&]() {
        gmr_versions_t v{};
        CHECK(gmr_versions(gr, &v) == GMR_OK);
        return v.generation;
    };
    for (int i = 0; i < FX_ENERGY_COUNT; ++i) {
        const auto &x = fx_energy[i];
        now += 100;
        CHECK(am.on_mqtt_message(now, m.mqtt_energy_topic, x.payload, x.size, false));
        const auto before = generation();
        CHECK(send(x.extended) == 0);
        CHECK(generation() == before + 1);
        compare();
    }
    uint16_t words[122];
    std::memcpy(words, fx_energy[0].extended, sizeof words);
    words[0] = words[121] = 100;
    words[1] = 100;
    now += 10;
    CHECK(send(words, 30) == 3);
    CHECK(send(words, 121) == 3);
    auto reject = [&](int offset, uint16_t value) {
        const auto old = words[offset];
        words[offset] = value;
        CHECK(send(words) == 3);
        words[offset] = old;
        compare();   // the entire previous sample must survive
    };
    reject(121, 99); reject(2, 0xFFFF); reject(29, 1);
    reject(30, 0xE209); reject(30, 0xE303); reject(30, 0xE2FE);
    reject(33, 0); reject(33, 0x0161); reject(42, 0x4100);
    reject(120, 1); reject(32, 1);
    reject(3, 0x7FFF);  // PV exceeds its allowed range
    const uint16_t low = words[43];
    words[43] = 0x4241;
    reject(31, 0xF000); // 1,000,001 W
    words[43] = low;
    uint8_t single[8], response[8] = {};
    CHECK(ar.on_rtu_frame(now, single, fc6(single, 17, 1001, 34), response, sizeof response) == 5);
    CHECK(response[2] == 3);
    uint16_t duplicate[122];
    std::memcpy(duplicate, words, sizeof words);
    std::memcpy(duplicate + 44, duplicate + 33, 20);
    CHECK(send(duplicate) == 3);
    compare();
    const auto before = generation();
    const auto beats = ar.diagnostics(now).heartbeats;
    now -= 20;
    CHECK(send(words) == 4);   // older than the last registry write
    now += 20;
    CHECK(generation() == before && ar.diagnostics(now).heartbeats == beats);
    compare();
    CHECK(send(words) == 0);
    CHECK(am.on_mqtt_message(now, m.mqtt_energy_topic, fx_energy[0].payload, fx_energy[0].size, false));
    compare();
    now += 30000;
    words[1]++;
    CHECK(send(words) == 3);  // replay cannot renew the source
    compare();
    now++;
    ar.tick(now); am.tick(now);
    CHECK(st(ar, now, 1) == COMM_STATE_STALE);
    compare();
    now++;
    words[0] = words[121] = 1;
    reject(1, 100); // unchanged heartbeat cannot revive expired data
    CHECK(send(words) == 0);
    CHECK(am.on_mqtt_message(now, m.mqtt_energy_topic, fx_energy[0].payload, fx_energy[0].size, false));
    compare();
    // Both transports share the GMR writer. Check its limit independently of MQTT.
    now++;
    words[0] = words[121] = 2;
    words[1]++;
    const char full_name[] = "0123456789ABCDEFGHIJ";
    for (int i = 0; i < 10; ++i)
        words[33 + i] = (uint16_t)((full_name[2*i] << 8) | full_name[2*i+1]);
    CHECK(send(words) == 0);
    gmr_sample_t name{};
    CHECK(gmr_read(gr, GMR_LOCAL, COMM_GMR_CONSUMER_FIRST_HANDLE, now, &name) == GMR_OK);
    CHECK(name.quality == GMR_VALID && !std::memcmp(name.value.text, full_name, sizeof full_name));
    ar.stop(now); am.stop(now);
    gmr_destroy(gr); gmr_destroy(gm);
}

int run_cases(const comm_mapping_t *m) {
    panel_clock();
    energy_v2_parity();
    energy_bank_round_trip();
    config_validation(m); only_selected_transport_exists(m); rtu_coherence_and_framing(m);
    rtu_full_bank_per_sequence(m); expiry_without_snapshot(m); mqtt_session_guard(m);
    mqtt_boundaries(m); mqtt_liveness_without_heartbeat(m); mqtt_retained_and_connection(m); max_age(m); clock_wraparound(m); c_bridge(m);
    return bad;
}
