// Portable parts of the ESP-IDF driver layer: settings loading and RTU framing.
// The ESP glue itself (UART, NVS) is compiled by the firmware CI only.
#include <cstdio>
#include <cstring>

#include "communication_adapter.h"
#include "communication_rtu_framer.h"
#include "communication_settings.h"
#include "communication_uart.h"
#include "fixture_types.h"

static int bad = 0;
static comm_config_t fresh(comm_config_t c) { c.registry = fx_registry(c.mapping); return c; }   // each adapter owns its registry
static comm_config_t withreg(comm_config_t c) { c.registry = fx_registry(c.mapping); return c; }
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL driver_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

struct Kv { const char *key, *value; };
struct Store { const Kv *items; int count; };
static comm_kv_result_t get(void *ctx, const char *key, char *out, size_t cap) {
    const Store *s = (const Store *)ctx;
    for (int i = 0; i < s->count; i++)
        if (!std::strcmp(s->items[i].key, key)) {
            if (std::strlen(s->items[i].value) >= cap) return COMM_KV_ERROR;   // like NVS: too small a buffer is a failure
            std::strcpy(out, s->items[i].value);
            return COMM_KV_OK;
        }
    return COMM_KV_ABSENT;
}
template <size_t N> static comm_error_t load(comm_settings_t *out, const Kv (&items)[N]) {
    Store s = {items, (int)N};
    return comm_settings_load(out, get, &s);
}
static comm_error_t load_empty(comm_settings_t *out) { Store s = {nullptr, 0}; return comm_settings_load(out, get, &s); }

static void settings() {
    static comm_settings_t st;
    // Nothing stored: fail closed, default transport is modbus_rtu, nothing is invented.
    CHECK(load_empty(&st) == COMM_ERR_UNASSIGNED_RTU);
    CHECK(st.config.transport == COMM_TRANSPORT_MODBUS_RTU && st.config.heartbeat_timeout_ms == 30000);
    CHECK(st.rtu_baud == 0 && st.mapping.rtu_slave_address == 0 && st.mapping.rtu_bank_base < 0);

    const Kv rtu_ok[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "19200"}, {"rtu_par", "even"}, {"hb_ms", "20000"}};
    CHECK(load(&st, rtu_ok) == COMM_OK);
    CHECK(st.config.heartbeat_timeout_ms == 20000 && st.rtu_baud == 19200 && st.rtu_parity == COMM_PARITY_EVEN);
    CHECK(st.mapping.rtu_slave_address == 17 && st.mapping.rtu_bank_base == 100 && st.mapping.signal_count == 15);
    smarthome::CommunicationAdapter a;
    CHECK(a.start(withreg(st.config), 0) == COMM_OK);          // the loaded config is directly usable
    a.stop(0);
    CHECK(st.mapping.rtu_commit_offset == 29);
    const Kv extended[] = {{"rtu_slave","17"},{"rtu_base","1000"},{"rtu_baud","19200"},{"rtu_par","even"},{"rtu_energy_v","2"}};
    CHECK(load(&st, extended) == COMM_OK && st.mapping.rtu_commit_offset == 121);
    const Kv unknown[] = {{"rtu_slave","17"},{"rtu_base","1000"},{"rtu_baud","19200"},{"rtu_par","even"},{"rtu_energy_v","3"}};
    CHECK(load(&st, unknown) == COMM_ERR_SETTING);

    // Each missing RTU assignment keeps the transport disabled.
    const Kv no_slave[] = {{"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
    CHECK(load(&st, no_slave) == COMM_ERR_UNASSIGNED_RTU);
    const Kv no_base[] = {{"rtu_slave", "17"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
    CHECK(load(&st, no_base) == COMM_ERR_UNASSIGNED_RTU);
    const Kv no_baud[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_par", "none"}};
    CHECK(load(&st, no_baud) == COMM_ERR_UNASSIGNED_RTU);
    const Kv no_parity[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}};
    CHECK(load(&st, no_parity) == COMM_ERR_UNASSIGNED_RTU);

    // Malformed values are errors, never coerced.
    const char *bad_numbers[] = {"", "12x", "-1", "+5", " 5", "5 ", "1e3", "0x10", "99999999999", "4294967296"};
    for (const char *v : bad_numbers) {
        const Kv k[] = {{"rtu_slave", v}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
        CHECK(load(&st, k) == COMM_ERR_SETTING);
    }
    const Kv slave_256[] = {{"rtu_slave", "256"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
    CHECK(load(&st, slave_256) == COMM_ERR_SETTING);
    const Kv slave_248[] = {{"rtu_slave", "248"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
    CHECK(load(&st, slave_248) == COMM_ERR_UNASSIGNED_RTU);   // parses, but is outside 1..247
    const Kv base_big[] = {{"rtu_slave", "17"}, {"rtu_base", "65536"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}};
    CHECK(load(&st, base_big) == COMM_ERR_SETTING);
    const Kv baud_odd[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9601"}, {"rtu_par", "none"}};
    CHECK(load(&st, baud_odd) == COMM_ERR_SETTING);
    const Kv par_odd[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "mark"}};
    CHECK(load(&st, par_odd) == COMM_ERR_SETTING);
    const Kv hb_low[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {"hb_ms", "999"}};
    CHECK(load(&st, hb_low) == COMM_ERR_HEARTBEAT_TIMEOUT);
    // A storage fault is not "absent": it must not silently fall back to a default.
    struct Faulty { static comm_kv_result_t get(void *, const char *, char *, size_t) { return COMM_KV_ERROR; } };
    CHECK(comm_settings_load(&st, Faulty::get, nullptr) == COMM_ERR_TRANSPORT_NAME);
    const Kv unknown_transport[] = {{"transport", "auto"}};
    CHECK(load(&st, unknown_transport) == COMM_ERR_TRANSPORT_NAME);

    // MQTT: topics by signal index in mapping order; exact topics only. Outside live mode every mapped signal,
    // including the per-phase readings, needs a topic.
    const Kv mq_ok[] = {{"transport", "mqtt"}, {"t_hb", "site/a/hb"}, {"t0", "site/a/pv"}, {"t1", "site/a/grid"}, {"t2", "site/a/house"},
        {"t3", "site/a/l1a"}, {"t4", "site/a/l2a"}, {"t5", "site/a/l3a"}, {"t6", "site/a/l1w"}, {"t7", "site/a/l2w"}, {"t8", "site/a/l3w"},
        {"t9", "site/a/pvd"}, {"t10", "site/a/housed"}, {"t11", "site/a/vt"}, {"t12", "site/a/nt"}, {"t13", "site/a/batw"}, {"t14", "site/a/soc"}};
    CHECK(load(&st, mq_ok) == COMM_OK && st.config.transport == COMM_TRANSPORT_MQTT);
    CHECK(!std::strcmp(st.mapping.signals[1].mqtt_topic, "site/a/grid") && !std::strcmp(st.mapping.mqtt_heartbeat_topic, "site/a/hb"));
    CHECK(a.start(withreg(st.config), 0) == COMM_OK); a.stop(0);
    // Live telemetry commissioning allows a broker-only connection and rejects RTU and named operations.
    CHECK(comm_live_mqtt_validate(nullptr) == COMM_ERR_SETTING);
    CHECK(comm_live_mqtt_validate(&st) == COMM_ERR_NETWORK);
    const Kv live[] = {{"transport", "mqtt"}, {"t_energy", "test/energy"}, {"wifi_ssid", "test-network"},
        {"mqtt_uri", "mqtts://broker.example"}, {"mqtt_user", "reader"}, {"mqtt_pass", "test-secret"}};
    CHECK(load(&st, live) == COMM_OK);
    CHECK(comm_live_mqtt_validate(&st) == COMM_OK);
    std::strcpy(st.named_prefix, "test/management");
    CHECK(comm_live_mqtt_validate(&st) == COMM_ERR_SETTING);
    st.named_prefix[0] = 0;
    st.net.mqtt_user[0] = 0;
    CHECK(comm_live_mqtt_validate(&st) == COMM_ERR_NETWORK);
    const Kv broker_only[] = {{"transport", "mqtt"}, {"wifi_ssid", "test-network"},
        {"mqtt_uri", "mqtt://192.168.1.25:1883"}};
    Store broker_store = {broker_only, sizeof broker_only / sizeof broker_only[0]};
    CHECK(comm_settings_load_live_mqtt(&st, get, &broker_store) == COMM_OK);
    CHECK(comm_settings_load_live(&st, get, &broker_store) == COMM_OK);
    CHECK(st.config.transport==COMM_TRANSPORT_MQTT);
    static comm_settings_t serial;
    const Kv selected[]={{"transport","modbus_rtu"},{"rtu_base","1000"},{"rtu_slave","17"},
                         {"rtu_baud","19200"},{"rtu_par","even"},{"rtu_dir","3100"}};
    Store link={selected,5};
    CHECK(comm_settings_load_live_mqtt(&serial,get,&link)==COMM_ERR_SETTING);
    CHECK(comm_settings_load_live(&serial,get,&link)==COMM_OK);
    CHECK(serial.config.transport==COMM_TRANSPORT_MODBUS_RTU && !serial.net.wifi_ssid[0]);
    link.count=6;
    CHECK(comm_settings_load_live(&serial,get,&link)==COMM_ERR_SETTING);
    link.count=4;
    CHECK(comm_settings_load_live(&serial,get,&link)==COMM_ERR_UNASSIGNED_RTU);
    link.count=0;
    CHECK(comm_settings_load_live(&serial,get,&link)!=COMM_OK);
    CHECK(st.mapping.mqtt_heartbeat_topic == nullptr && st.mapping.mqtt_energy_topic == nullptr && st.signals[0].mqtt_topic == nullptr);
    CHECK(a.start(withreg(st.config), 0, true) == COMM_OK);
    a.stop(0);
    CHECK(load(&st, broker_only) == COMM_ERR_UNASSIGNED_MQTT);
    CHECK(load(&st, rtu_ok) == COMM_OK);
    CHECK(comm_live_mqtt_validate(&st) == COMM_ERR_SETTING);
    const Kv mq_missing[] = {{"transport", "mqtt"}, {"t_hb", "site/a/hb"}, {"t0", "site/a/pv"}, {"t1", "site/a/grid"}};
    CHECK(load(&st, mq_missing) == COMM_ERR_UNASSIGNED_MQTT);
    const Kv mq_nohb[] = {{"transport", "mqtt"}, {"t0", "a"}, {"t1", "b"}, {"t2", "c"}};
    CHECK(load(&st, mq_nohb) == COMM_ERR_UNASSIGNED_MQTT);
    const Kv mq_dup[] = {{"transport", "mqtt"}, {"t_hb", "a"}, {"t0", "a"}, {"t1", "b"}, {"t2", "c"}};
    CHECK(load(&st, mq_dup) == COMM_ERR_DUPLICATE_ID);
    const char *bad_topics[] = {"site/#", "site/+/pv", "", "site/pv\n", "site/pv\x01"};
    for (const char *t : bad_topics) {
        const Kv k[] = {{"transport", "mqtt"}, {"t_hb", "h"}, {"t0", t}, {"t1", "b"}, {"t2", "c"}};
        CHECK(load(&st, k) == COMM_ERR_SETTING);
    }
    char longtopic[200]; std::memset(longtopic, 'a', sizeof longtopic - 1); longtopic[sizeof longtopic - 1] = 0;
    const Kv too_long[] = {{"transport", "mqtt"}, {"t_hb", "h"}, {"t0", longtopic}, {"t1", "b"}, {"t2", "c"}};
    CHECK(load(&st, too_long) == COMM_ERR_SETTING);
    // RTU assignments are irrelevant to (and not required by) an MQTT setup.
    CHECK(load(&st, mq_ok) == COMM_OK && st.mapping.rtu_slave_address == 0);
    CHECK(!std::strcmp(comm_error_name(COMM_ERR_SETTING), "setting") && !std::strcmp(comm_error_name(COMM_ERR_DISABLED), "disabled"));
}

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
// A complete FC16 write of the whole 11-register test bank.
static size_t bank_frame(uint8_t *f, uint16_t seq, uint16_t hb, uint16_t pv_lo) {
    const uint16_t regs[] = {seq, hb, 15, 0, pv_lo, 65535, 64036, 1700, 0, 755, seq};
    size_t k = 0; f[k++] = 17; f[k++] = 16; f[k++] = 0; f[k++] = 100; f[k++] = 0; f[k++] = 11; f[k++] = 22;
    for (uint16_t r : regs) { f[k++] = r >> 8; f[k++] = (uint8_t)r; }
    const uint16_t c = crc16(f, k); f[k++] = (uint8_t)c; f[k++] = (uint8_t)(c >> 8);
    return k;
}
// Feeds one line "chunk" and, if boundary, the UART RX-timeout event; returns whether the adapter answered.
static bool deliver(comm_rtu_framer_t *f, smarthome::CommunicationAdapter &a, uint32_t t, const uint8_t *d, size_t n, bool boundary) {
    comm_rtu_framer_push(f, d, n);
    if (!boundary) return false;
    const uint8_t *fr; size_t len; uint8_t resp[16];
    return comm_rtu_framer_boundary(f, &fr, &len) && a.on_rtu_frame(t, fr, len, resp, sizeof resp) > 0;
}
static double pv(smarthome::CommunicationAdapter &a, uint32_t t, comm_signal_state_t *st) {
    comm_live_data_t d; a.snapshot(t, &d); *st = d.signals[0].state; return d.signals[0].value;
}

static void framer() {
    comm_rtu_framer_t f; comm_rtu_framer_init(&f);
    const uint8_t *fr; size_t n;
    CHECK(COMM_RTU_RX_TIMEOUT_SYMBOLS >= 2 && COMM_RTU_RX_TIMEOUT_SYMBOLS <= 3);   // within 1.5..3.5 characters
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n));                    // nothing pending
    const uint8_t a3[] = {1, 2, 3}, b2[] = {4, 5};
    comm_rtu_framer_push(&f, a3, sizeof a3); comm_rtu_framer_push(&f, b2, sizeof b2);   // chunks of ONE frame
    CHECK(comm_rtu_framer_boundary(&f, &fr, &n) && n == 5 && !std::memcmp(fr, "\x01\x02\x03\x04\x05", 5));
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n));                    // the boundary consumes the frame
    comm_rtu_framer_push(&f, nullptr, 4); comm_rtu_framer_push(&f, a3, 0);
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n));                    // null / empty chunks are ignored

    // Line errors (parity, framing, break, FIFO or ring-buffer overflow) poison the frame in progress;
    // everything up to the next boundary is dropped, then the next frame is clean (resync on silence).
    comm_rtu_framer_push(&f, a3, sizeof a3); comm_rtu_framer_mark_bad(&f); comm_rtu_framer_push(&f, b2, sizeof b2);
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n) && comm_rtu_framer_dropped(&f) == 1);
    comm_rtu_framer_push(&f, b2, sizeof b2);
    CHECK(comm_rtu_framer_boundary(&f, &fr, &n) && n == 2);
    comm_rtu_framer_mark_bad(&f);                                     // an error on an empty frame still costs the next boundary
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n) && comm_rtu_framer_dropped(&f) == 2);
    // A frame longer than the 256-byte ADU is dropped whole, never truncated.
    uint8_t big[100]; std::memset(big, 7, sizeof big);
    for (int i = 0; i < 3; i++) comm_rtu_framer_push(&f, big, sizeof big);
    CHECK(!comm_rtu_framer_boundary(&f, &fr, &n) && comm_rtu_framer_overflows(&f) == 1 && comm_rtu_framer_dropped(&f) == 3);
    comm_rtu_framer_push(&f, a3, sizeof a3);
    CHECK(comm_rtu_framer_boundary(&f, &fr, &n) && n == 3);
}

// The framer feeding the real adapter: what the UART task does, with the boundary being the UART's RX timeout event.
static void framer_with_adapter(const comm_mapping_t *m) {
    uint8_t f1[64], f2[64], both[128]; comm_signal_state_t st;
    const size_t n1 = bank_frame(f1, 1, 1, 100), n2 = bank_frame(f2, 2, 2, 200);
    comm_config_t cfg = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};

    {   // Two valid frames separated by a legal gap: both are applied, in order.
        smarthome::CommunicationAdapter a; CHECK(a.start(fresh(cfg), 0) == COMM_OK);
        comm_rtu_framer_t f; comm_rtu_framer_init(&f);
        CHECK(deliver(&f, a, 10, f1, n1, true) && pv(a, 10, &st) == 100 && st == COMM_STATE_VALID);
        CHECK(deliver(&f, a, 20, f2, n2, true) && pv(a, 20, &st) == 200 && st == COMM_STATE_VALID);
    }
    {   // The same bytes without a boundary are one garbage frame: rejected as a whole, nothing applied.
        smarthome::CommunicationAdapter a; CHECK(a.start(fresh(cfg), 0) == COMM_OK);
        comm_rtu_framer_t f; comm_rtu_framer_init(&f);
        std::memcpy(both, f1, n1); std::memcpy(both + n1, f2, n2);
        CHECK(!deliver(&f, a, 10, both, n1 + n2, true));
        pv(a, 10, &st); CHECK(st == COMM_STATE_MISSING && a.diagnostics(10).rtu_crc_errors == 1);
    }
    {   // A partial frame followed by the gap is rejected; the next full frame is applied.
        smarthome::CommunicationAdapter a; CHECK(a.start(fresh(cfg), 0) == COMM_OK);
        comm_rtu_framer_t f; comm_rtu_framer_init(&f);
        CHECK(!deliver(&f, a, 10, f1, n1 / 2, true));
        pv(a, 10, &st); CHECK(st == COMM_STATE_MISSING);
        CHECK(deliver(&f, a, 20, f2, n2, true) && pv(a, 20, &st) == 200 && st == COMM_STATE_VALID);
    }
    {   // Chunks of one frame split at arbitrary points (UART threshold events) are still one frame.
        smarthome::CommunicationAdapter a; CHECK(a.start(fresh(cfg), 0) == COMM_OK);
        comm_rtu_framer_t f; comm_rtu_framer_init(&f);
        CHECK(!deliver(&f, a, 10, f1, 7, false) && !deliver(&f, a, 10, f1 + 7, 20, false));
        CHECK(deliver(&f, a, 10, f1 + 27, n1 - 27, true) && pv(a, 10, &st) == 100);
    }
    {   // Overflow (or any line error) mid-frame, then a valid frame: the broken one is dropped, the next applied.
        smarthome::CommunicationAdapter a; CHECK(a.start(fresh(cfg), 0) == COMM_OK);
        comm_rtu_framer_t f; comm_rtu_framer_init(&f);
        comm_rtu_framer_push(&f, f1, n1 / 2); comm_rtu_framer_mark_bad(&f); comm_rtu_framer_push(&f, f1 + n1 / 2, n1 - n1 / 2);
        CHECK(!deliver(&f, a, 10, nullptr, 0, true));
        pv(a, 10, &st); CHECK(st == COMM_STATE_MISSING && a.diagnostics(10).rtu_frames_ok == 0);
        CHECK(deliver(&f, a, 20, f2, n2, true) && pv(a, 20, &st) == 200 && st == COMM_STATE_VALID);
        uint8_t big[300]; std::memset(big, 0x55, sizeof big);
        comm_rtu_framer_push(&f, big, sizeof big);                   // ring-buffer-style overflow: longer than any ADU
        CHECK(!deliver(&f, a, 30, nullptr, 0, true));
        uint8_t f3[64]; const size_t n3 = bank_frame(f3, 3, 3, 300);     // newer than the last accepted sequence
        CHECK(deliver(&f, a, 40, f3, n3, true) && pv(a, 40, &st) == 300);
    }
}

// ---- UART ownership policy, against a fake driver ----
struct FakeUart {
    bool installed_by_other = false, install_fails = false, configure_fails = false;
    int is_installed_calls = 0, install_calls = 0, configure_calls = 0, remove_calls = 0;
    bool ours = false;
};
static bool f_is_installed(void *c, int) { FakeUart *u = (FakeUart *)c; u->is_installed_calls++; return u->installed_by_other || u->ours; }
static bool f_install(void *c, int) { FakeUart *u = (FakeUart *)c; u->install_calls++; if (u->install_fails) return false; u->ours = true; return true; }
static bool f_configure(void *c, const comm_uart_params_t *) { FakeUart *u = (FakeUart *)c; u->configure_calls++; return !u->configure_fails; }
static void f_remove(void *c, int) { FakeUart *u = (FakeUart *)c; u->remove_calls++; u->ours = false; }
static comm_uart_ops_t ops(FakeUart *u) { return {u, f_is_installed, f_install, f_configure, f_remove}; }
static comm_uart_params_t good() { return {1, 15, 16, 17, 9600, COMM_PARITY_EVEN}; }

static void uart_open_policy() {
    const int board[] = {4, 8, 9, 5, 7, 14};      // stand-ins for LCD / touch / I2C pins
    const int none[] = {0};
    FakeUart u; comm_uart_ops_t o = ops(&u); comm_uart_params_t p = good();
    CHECK(comm_uart_open(&o, &p, board, 6, 0) == COMM_OK && u.install_calls == 1 && u.configure_calls == 1 && u.remove_calls == 0);

    // Pins that are not assigned: nothing is touched, not even a query.
    for (int which = 0; which < 3; which++) {
        FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good();
        (which == 0 ? q.tx : which == 1 ? q.rx : q.de) = -1;
        CHECK(comm_uart_open(&ov, &q, board, 6, 0) == COMM_ERR_UNASSIGNED_RTU && v.is_installed_calls == 0 && v.install_calls == 0);
    }
    { FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good(); q.baud = 0;
      CHECK(comm_uart_open(&ov, &q, board, 6, 0) == COMM_ERR_UNASSIGNED_RTU && v.install_calls == 0); }
    { FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good(); q.parity = COMM_PARITY_UNSET;
      CHECK(comm_uart_open(&ov, &q, board, 6, 0) == COMM_ERR_UNASSIGNED_RTU && v.install_calls == 0); }
    // Duplicated pins, reserved pins, bad port: rejected before any driver call.
    struct Case { int port, tx, rx, de; } bad_cases[] = {
        {1, 15, 15, 17}, {1, 15, 16, 15}, {1, 15, 16, 16},        // duplicates
        {1, 4, 16, 17}, {1, 15, 8, 17}, {1, 15, 16, 9},           // board LCD/touch/I2C pins
        {1, 0, 16, 17}, {1, 15, 46, 17}, {1, 15, 16, 45},         // strapping
        {1, 19, 16, 17}, {1, 15, 20, 17},                          // USB
        {1, 26, 16, 17}, {1, 15, 32, 17}, {1, 15, 16, 37},        // flash / PSRAM
        {1, 43, 16, 17}, {1, 15, 44, 17},                          // console UART0 pins
        {1, 22, 16, 17}, {1, 15, 49, 17}, {1, 15, 16, 100},       // not GPIOs of the chip
        {0, 15, 16, 17}, {3, 15, 16, 17}, {-2, 15, 16, 17}};      // console port / out of range
    for (const Case &c : bad_cases) {
        FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good(); q.port = c.port; q.tx = c.tx; q.rx = c.rx; q.de = c.de;
        CHECK(comm_uart_open(&ov, &q, board, 6, 0) == COMM_ERR_SETTING && v.is_installed_calls == 0 && v.install_calls == 0);
    }
    { FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good(); q.port = 2;
      CHECK(comm_uart_open(&ov, &q, none, 0, 2) == COMM_ERR_SETTING && v.install_calls == 0); }   // console on that port
    { FakeUart v; comm_uart_ops_t ov = ops(&v); comm_uart_params_t q = good();
      CHECK(comm_uart_open(&ov, &q, none, 0, -1) == COMM_OK && v.install_calls == 1); }            // a legal setup passes with no board list

    // The port already belongs to someone else: do not install over it, do not delete it.
    { FakeUart v; v.installed_by_other = true; comm_uart_ops_t ov = ops(&v);
      CHECK(comm_uart_open(&ov, &p, board, 6, 0) == COMM_ERR_DRIVER);
      CHECK(v.install_calls == 0 && v.configure_calls == 0 && v.remove_calls == 0 && v.installed_by_other); }
    // Our install fails: there is nothing of ours to delete.
    { FakeUart v; v.install_fails = true; comm_uart_ops_t ov = ops(&v);
      CHECK(comm_uart_open(&ov, &p, board, 6, 0) == COMM_ERR_DRIVER && v.install_calls == 1 && v.remove_calls == 0); }
    // Our install succeeds but the setup fails: delete exactly the driver we installed.
    { FakeUart v; v.configure_fails = true; comm_uart_ops_t ov = ops(&v);
      CHECK(comm_uart_open(&ov, &p, board, 6, 0) == COMM_ERR_DRIVER && v.install_calls == 1 && v.remove_calls == 1 && !v.ours); }
}

int run_driver_cases(const comm_mapping_t *m) { settings(); framer(); framer_with_adapter(m); uart_open_policy(); return bad; }
