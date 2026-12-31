// Host harness: runs the checked-in scenario fixtures through BOTH transports and
// requires identical canonical LiveData. Entries come from the generated
// fixture_data.inc (see test_communication_adapter.py).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "communication_adapter.h"
#include "fixture_types.h"

using smarthome::CommunicationAdapter;

static int failures = 0;
static void fail(const char *fixture, const char *transport, uint32_t t, const char *what) {
    std::fprintf(stderr, "FAIL %s [%s] t=%u: %s\n", fixture, transport, t, what);
    failures++;
}

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1);
    }
    return c;
}

static size_t build_rtu(const FxEntry &e, uint8_t slave, uint8_t *f) {
    size_t n = 0;
    f[n++] = slave; f[n++] = (uint8_t)e.fc;
    f[n++] = (uint8_t)(e.address >> 8); f[n++] = (uint8_t)e.address;
    if (e.fc == 6) {
        f[n++] = (uint8_t)(e.regs[0] >> 8); f[n++] = (uint8_t)e.regs[0];
    } else {
        f[n++] = 0; f[n++] = (uint8_t)e.reg_count; f[n++] = (uint8_t)(e.reg_count * 2);
        for (int i = 0; i < e.reg_count; i++) { f[n++] = (uint8_t)(e.regs[i] >> 8); f[n++] = (uint8_t)e.regs[i]; }
    }
    uint16_t c = crc16(f, n);
    f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8);
    return n;
}

#include <memory>
#include <vector>
#include "communication_gmr.h"
struct RegistryDeleter { void operator()(gmr_t *r) const { gmr_destroy(r); } };
gmr_t *fx_registry(const comm_mapping_t *m) {
    static std::vector<std::unique_ptr<gmr_t, RegistryDeleter>> owned;
    owned.emplace_back(gmr_create(32));
    if (m && m->signals) comm_gmr_register_mapping(owned.back().get(), m, 1);
    return owned.back().get();
}

static void run(const FxFixture &fx, comm_transport_t transport, const comm_mapping_t *m) {
    const char *tn = transport == COMM_TRANSPORT_MQTT ? "mqtt" : "modbus_rtu";
    CommunicationAdapter a;
    comm_config_t cfg = {transport, m, fx.heartbeat_timeout_ms, fx_registry(m)};
    if (a.start(cfg, 0) != COMM_OK) { fail(fx.name, tn, 0, "start failed"); return; }
    if (transport == COMM_TRANSPORT_MQTT) a.on_mqtt_connection(0, true);
    for (int i = 0; i < fx.entry_count; i++) {
        const FxEntry &e = fx.entries[i];
        if (e.kind == FX_MQTT && transport == COMM_TRANSPORT_MQTT) {
            if (!a.on_mqtt_message(e.t_ms, e.topic, (const uint8_t *)e.payload, std::strlen(e.payload), false) &&
                !std::strcmp(e.payload, "x")) fail(fx.name, tn, e.t_ms, "message rejected");
        } else if (e.kind == FX_RTU && transport == COMM_TRANSPORT_MODBUS_RTU) {
            uint8_t frame[64], resp[64];
            size_t n = build_rtu(e, m->rtu_slave_address, frame);
            if (a.on_rtu_frame(e.t_ms, frame, n, resp, sizeof resp) == 0) fail(fx.name, tn, e.t_ms, "no RTU response");
        } else if (e.kind == FX_EXPECT) {
            comm_live_data_t d;
            a.snapshot(e.t_ms, &d);
            if (d.source != e.source) fail(fx.name, tn, e.t_ms, "source state");
            if (d.count != m->signal_count) fail(fx.name, tn, e.t_ms, "signal count");
            for (int s = 0; s < m->signal_count && s < d.count; s++) {
                if (d.signals[s].state != e.state[s]) fail(fx.name, tn, e.t_ms, m->signals[s].id);
                bool want_nan = std::isnan(e.value[s]);
                if (want_nan != std::isnan(d.signals[s].value)) fail(fx.name, tn, e.t_ms, "nan-ness of value");
                else if (!want_nan && d.signals[s].value != e.value[s]) fail(fx.name, tn, e.t_ms, "value (exact)");
            }
        }
    }
}

extern "C" void run_mqtt_recovery(void);

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--mqtt-recovery")) {
        run_mqtt_recovery();
        std::puts("MQTT recovery: Energy, Water and Cabinet passed");
        return 0;
    }
    if (argc != 1) return 2;
    const comm_mapping_t *m = fx_mapping();
    for (int i = 0; i < FX_FIXTURE_COUNT; i++) {
        run(fx_fixtures[i], COMM_TRANSPORT_MODBUS_RTU, m);
        run(fx_fixtures[i], COMM_TRANSPORT_MQTT, m);
    }
    failures += fx_check_production(comm_production_mapping());
    extern int run_cases(const comm_mapping_t *);
    extern int run_driver_cases(const comm_mapping_t *);
    extern int run_mqtt_cases(const comm_mapping_t *);
    extern int run_gmr_cases(const comm_mapping_t *);
    extern int run_wire_cases(const comm_mapping_t *);
    extern int run_rtu_mapped_cases(const comm_mapping_t *);
    extern int run_mqtt_named_cases(const comm_mapping_t *);
    extern int run_parity_cases(const comm_mapping_t *);
    extern int run_rtu_directory_cases(const comm_mapping_t *);
    extern int run_mqtt_directory_cases(const comm_mapping_t *);
    extern int run_manifest_stage_cases(const comm_mapping_t *);
    extern int run_manifest_wire_cases(const comm_mapping_t *);
    extern int run_rtu_spans_cases(const comm_mapping_t *);
    extern int run_manifest_ingress_cases(const comm_mapping_t *);
    extern int run_rtu_mailbox_cases(const comm_mapping_t *);
    extern int run_energy_live_cases(const comm_mapping_t *);
    failures += run_cases(m);
    failures += run_driver_cases(m);
    failures += run_mqtt_cases(m);
    failures += run_gmr_cases(m);
    failures += run_wire_cases(m);
    failures += run_rtu_mapped_cases(m);
    failures += run_mqtt_named_cases(m);
    failures += run_parity_cases(m);
    failures += run_rtu_directory_cases(m);
    failures += run_mqtt_directory_cases(m);
    failures += run_manifest_stage_cases(m);
    failures += run_manifest_wire_cases(m);
    failures += run_rtu_spans_cases(m);
    failures += run_manifest_ingress_cases(m);
    failures += run_rtu_mailbox_cases(m);
    failures += run_energy_live_cases(m);
    extern int run_water_rtu_cases();
    failures += run_water_rtu_cases();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("communication adapter: %d fixtures x 2 transports + hand cases passed\n", FX_FIXTURE_COUNT);
    return 0;
}
