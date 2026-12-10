// The adapter and the Global Memory Register (#54, increment A): the registry owns every value,
// the adapter only translates transport input into registry writes.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL gmr_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static const char *HB = "test/telemetry/heartbeat";
static const char *PV = "test/telemetry/pv_power";
static const char *GRID = "test/telemetry/grid_power";
static const char *TANK = "test/telemetry/tank_level_pct";

static bool mq(CommunicationAdapter &a, uint64_t t, const char *topic, const char *payload, bool retained = false) {
    return a.on_mqtt_message(t, topic, (const uint8_t *)payload, std::strlen(payload), retained);
}
static gmr_sample_t read(gmr_t *r, gmr_handle_t h, uint64_t now, gmr_actor_t who = GMR_LOCAL) {
    gmr_sample_t s{};
    CHECK(gmr_read(r, who, h, now, &s) == GMR_OK);
    return s;
}
static gmr_versions_t versions(gmr_t *r) { gmr_versions_t v{}; CHECK(gmr_versions(r, &v) == GMR_OK); return v; }
static gmr_handle_t find(gmr_t *r, const char *name) { gmr_handle_t h = 0; CHECK(gmr_find(r, GMR_LOCAL, name, &h) == GMR_OK); return h; }

struct Mqtt {
    gmr_t *reg;
    CommunicationAdapter a;
    explicit Mqtt(const comm_mapping_t *m, uint32_t hb = 10000, bool connect = true) : reg(fx_registry(m)) {
        comm_config_t c = {COMM_TRANSPORT_MQTT, m, hb, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        if (connect) a.on_mqtt_connection(0, true);
    }
};

static void bootstrap_and_policy() {
    gmr_t *r = gmr_create(32);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_OK);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_OK);                       // idempotent: dashboard and transport may both call it
    // 15 mapping signals and 8 consumer slots of two entities each (#104).
    CHECK(versions(r).count == 31 && versions(r).revision == 31);
    gmr_t *small = gmr_create(30);
    CHECK(comm_gmr_bootstrap_energy(small) == GMR_CAPACITY && versions(small).count == 0);   // all or nothing
    gmr_destroy(small);
    CHECK(find(r, "energy.pv_power") == 1 && find(r, "energy.grid_power") == 2 && find(r, "energy.house_power") == 3);
    gmr_descriptor_t d{};
    CHECK(gmr_describe(r, GMR_LOCAL, 2, &d) == GMR_OK && !std::strcmp(d.unit, "W") && !std::strcmp(d.group, "energy"));
    CHECK(d.type == GMR_F64 && d.write_mask == GMR_TRANSPORT && d.range_enabled && d.min == -1000000.0 && d.max == 1000000.0);
    CHECK(!d.modbus_mapped && d.mqtt_topic[0] == 0);                     // no production address or topic is invented
    CHECK(find(r, "energy.l1_current") == 4 && find(r, "energy.l3_power") == 9);
    CHECK(gmr_describe(r, GMR_LOCAL, 4, &d) == GMR_OK && !std::strcmp(d.unit, "A"));    // per-phase current is in amperes
    // Day counters and tariff registers in kWh, battery power in W, state of charge in % (#104).
    CHECK(find(r, "energy.pv_today_energy") == 10 && find(r, "energy.battery_soc") == 15);
    CHECK(gmr_describe(r, GMR_LOCAL, 10, &d) == GMR_OK && !std::strcmp(d.unit, "kWh") && d.min == 0.0 && d.max == 1000000.0);
    CHECK(gmr_describe(r, GMR_LOCAL, 13, &d) == GMR_OK && !std::strcmp(d.unit, "kWh"));
    CHECK(gmr_describe(r, GMR_LOCAL, 14, &d) == GMR_OK && !std::strcmp(d.unit, "W") && d.min == -1000000.0);
    CHECK(gmr_describe(r, GMR_LOCAL, 15, &d) == GMR_OK && !std::strcmp(d.unit, "%") && d.max == 100.0);

    // Only the transport produces these values: another actor is denied and nothing changes.
    gmr_sample_t s{};
    s.type = GMR_F64; s.quality = GMR_VALID; s.value.f64 = 5.0; s.received_ms = 10;
    CHECK(gmr_write(r, GMR_LOCAL, 1, &s) == GMR_DENIED && gmr_write(r, GMR_SIMULATOR, 1, &s) == GMR_DENIED);
    CHECK(read(r, 1, 11).quality == GMR_MISSING && versions(r).generation == 0);

    // The shared bootstrap is the source of the production names, in the production mapping's order.
    const comm_mapping_t *prod = comm_production_mapping();
    char name[GMR_NAME_CAP];
    for (int i = 0; i < prod->signal_count; i++)
        CHECK(comm_gmr_name(&prod->signals[i], name, sizeof name) && find(r, name) == (gmr_handle_t)(COMM_GMR_ENERGY_FIRST_HANDLE + i));
    CHECK(!comm_gmr_name(&prod->signals[0], name, 4) && !comm_gmr_name(nullptr, name, sizeof name));
    CHECK(comm_gmr_register_mapping(nullptr, prod, 1) == GMR_BAD_ARGUMENT && comm_gmr_register_mapping(r, nullptr, 1) == GMR_BAD_ARGUMENT);
    gmr_destroy(r);
}

static void binding(const comm_mapping_t *m) {
    CommunicationAdapter a;
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, nullptr};
    CHECK(a.start(c, 0) == COMM_ERR_GMR && !a.running());                // a registry is required, there is no hidden global

    gmr_t *empty = gmr_create(16);
    c.registry = empty;
    CHECK(a.start(c, 0) == COMM_ERR_GMR && !a.running());                // entities must exist: the adapter never registers production names
    CHECK(versions(empty).count == 0);
    gmr_destroy(empty);

    // A registry that lacks one of the entities.
    gmr_t *partial = gmr_create(16);
    comm_mapping_t three = *m; three.signal_count = 3;
    CHECK(comm_gmr_register_mapping(partial, &three, 1) == GMR_OK);
    c.registry = partial;
    CHECK(a.start(c, 0) == COMM_ERR_GMR);
    gmr_destroy(partial);

    // Incompatible descriptors are refused, one property at a time.
    struct Variant { const char *what; gmr_descriptor_t d; };
    for (int k = 0; k < 4; k++) {
        gmr_t *r = gmr_create(16);
        comm_mapping_t rest = *m; rest.signals = m->signals + 1; rest.signal_count = 3;
        CHECK(comm_gmr_register_mapping(r, &rest, 2) == GMR_OK);
        gmr_descriptor_t d{};
        std::strcpy(d.name, "energy.pv_power"); std::strcpy(d.display_name, "pv"); std::strcpy(d.group, "energy"); std::strcpy(d.owner, "x");
        d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_TRANSPORT;
        d.range_enabled = true; d.min = 0; d.max = 1000000; d.handle = 1;
        if (k == 0) d.type = GMR_F32;                      // wrong type
        if (k == 1) d.write_mask = GMR_LOCAL;              // the transport may not write it
        if (k == 2) d.max_age_ms = 5000;                   // TTL differs from the mapping
        if (k == 3) d.max = 10;                            // plausibility range narrower than the mapping's
        gmr_handle_t h = 0;
        CHECK(gmr_register(r, &d, &h) == GMR_OK);
        c.registry = r;
        CHECK(a.start(c, 0) == COMM_ERR_GMR && !a.running());
        gmr_destroy(r);
    }
    // The same descriptor made compatible binds.
    gmr_t *ok = gmr_create(16);
    CHECK(comm_gmr_register_mapping(ok, m, 1) == GMR_OK);
    c.registry = ok;
    CHECK(a.start(c, 0) == COMM_OK);
    gmr_destroy(ok);
}

static void values_live_in_the_registry(const comm_mapping_t *m) {
    Mqtt q(m);
    const gmr_handle_t pv = find(q.reg, "energy.pv_power"), grid = find(q.reg, "energy.grid_power");
    const gmr_handle_t tank = find(q.reg, "water.tank_level_pct");
    CHECK(read(q.reg, pv, 5).quality == GMR_MISSING);                                      // nothing until the source sends

    CHECK(mq(q.a, 10, HB, "1") && mq(q.a, 10, PV, "0") && mq(q.a, 10, GRID, "-1500") && mq(q.a, 10, TANK, "55.5"));
    // A dashboard reads straight from the registry, without calling the adapter.
    gmr_sample_t s = read(q.reg, pv, 11);
    CHECK(s.quality == GMR_VALID && s.type == GMR_F64 && s.value.f64 == 0.0 && s.received_ms == 10 && !s.sample_utc_known);   // a true zero is a valid value
    s = read(q.reg, grid, 11);
    CHECK(s.quality == GMR_VALID && s.value.f64 == -1500.0);                                    // signed export
    CHECK(read(q.reg, tank, 11).value.f64 == 55.5);
    CHECK(read(q.reg, find(q.reg, "energy.house_power"), 11).quality == GMR_MISSING);           // never sent

    // missing and invalid are reported as such; the old value does not survive.
    CHECK(mq(q.a, 20, PV, "null") && read(q.reg, pv, 21).quality == GMR_MISSING);
    CHECK(!mq(q.a, 20, GRID, "abc") && read(q.reg, grid, 21).quality == GMR_INVALID);
    mq(q.a, 20, GRID, "999999999");
    CHECK(read(q.reg, grid, 21).quality == GMR_INVALID);                                        // out of the mapped range
    CHECK(read(q.reg, grid, 21).value.f64 == 0.0);                                              // non-valid samples carry no value

    // The compatibility snapshot is derived from the registry and agrees with it.
    comm_live_data_t d;
    q.a.snapshot(30, &d);
    CHECK(d.source == COMM_SOURCE_ALIVE && d.signals[0].state == COMM_STATE_MISSING && d.signals[1].state == COMM_STATE_INVALID);
    CHECK(d.signals[3].state == COMM_STATE_VALID && d.signals[3].value == 55.5 && d.signals[3].updated_ms == 10);
    CHECK(d.generation == (uint32_t)versions(q.reg).generation);
    CHECK(q.a.diagnostics(30).gmr_write_failures == 0);
}

static void one_batch_per_input(const comm_mapping_t *m) {
    Mqtt q(m);
    const uint64_t g0 = versions(q.reg).generation;
    CHECK(mq(q.a, 10, HB, "1"));
    CHECK(versions(q.reg).generation == g0);                             // a heartbeat refreshes no value
    CHECK(mq(q.a, 11, PV, "100") && versions(q.reg).generation == g0 + 1);
    CHECK(mq(q.a, 12, PV, "100") && versions(q.reg).generation == g0 + 2);   // a new receive time is a change
    CHECK(!mq(q.a, 13, PV, "100", true) && versions(q.reg).generation == g0 + 2);   // retained: ignored, nothing written
    const uint64_t g1 = versions(q.reg).generation;
    CHECK(!mq(q.a, 14, "test/telemetry/unknown", "1") && versions(q.reg).generation == g1);
    CHECK(!mq(q.a, 14, HB, "x") && versions(q.reg).generation == g1);
}

// A full Modbus bank refresh reaches the registry as ONE atomic batch, so a reader can never
// see half of it.
static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
static size_t fc16(uint8_t *f, uint8_t slave, uint16_t address, const uint16_t *regs, int count) {
    size_t n = 0;
    f[n++] = slave; f[n++] = 16; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address;
    f[n++] = 0; f[n++] = (uint8_t)count; f[n++] = (uint8_t)(count * 2);
    for (int i = 0; i < count; i++) { f[n++] = (uint8_t)(regs[i] >> 8); f[n++] = (uint8_t)regs[i]; }
    const uint16_t c = crc16(f, n);
    f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8);
    return n;
}
// test mapping: slave 17, base 100, pv@3, grid@5, house@7 (low word first), tank@9, commit@10, validity bits 0..3
static void bank(uint16_t seq, uint16_t hb, int32_t pv, int32_t grid, uint16_t mask, uint16_t *b) {
    std::memset(b, 0, 11 * sizeof *b);
    b[0] = seq; b[1] = hb; b[2] = mask;
    b[3] = (uint16_t)((uint32_t)pv >> 16); b[4] = (uint16_t)pv;
    b[5] = (uint16_t)((uint32_t)grid >> 16); b[6] = (uint16_t)grid;
    b[10] = seq;
}

static void rtu_commit_is_atomic(const comm_mapping_t *m) {
    gmr_t *reg = fx_registry(m);
    CommunicationAdapter a;
    comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
    CHECK(a.start(c, 0) == COMM_OK);
    uint8_t f[64], r[16];
    uint16_t b[11];
    const gmr_handle_t pv = find(reg, "energy.pv_power"), grid = find(reg, "energy.grid_power");
    const uint64_t g0 = versions(reg).generation;

    bank(1, 1, 2500, -300, 0x0003, b);
    const size_t n = fc16(f, 17, 100, b, 11);
    CHECK(a.on_rtu_frame(10, f, n, r, sizeof r) == 8);
    CHECK(versions(reg).generation == g0 + 1);                           // all signals changed in a single generation
    CHECK(read(reg, pv, 11).value.f64 == 2500.0 && read(reg, grid, 11).value.f64 == -300.0);
    CHECK(read(reg, find(reg, "energy.house_power"), 11).quality == GMR_MISSING);   // validity bit clear
    // Both signals carry the same generation stamp: changes_since reports them together.
    gmr_handle_t changed[8]; size_t written = 0; uint64_t through = 0;
    CHECK(gmr_changes_since(reg, GMR_LOCAL, g0, changed, 8, &written, &through) == GMR_OK && written >= 2 && through == g0 + 1);

    // A duplicate commit and an incoherent transaction write nothing.
    CHECK(a.on_rtu_frame(11, f, n, r, sizeof r) == 8 && versions(reg).generation == g0 + 1);
    uint16_t half[1] = {7};
    const size_t k = fc16(f, 17, 100, half, 1);                          // begin only
    CHECK(a.on_rtu_frame(12, f, k, r, sizeof r) == 8 && versions(reg).generation == g0 + 1);
    CHECK(read(reg, pv, 13).value.f64 == 2500.0);
    CHECK(a.diagnostics(13).gmr_write_failures == 0);
}

static void source_loss_and_tick(const comm_mapping_t *m) {
    Mqtt q(m, 10000);
    gmr_descriptor_t mine{};                                             // somebody else's entity in the same registry
    std::strcpy(mine.name, "local.setting"); std::strcpy(mine.display_name, "setting"); std::strcpy(mine.group, "local"); std::strcpy(mine.owner, "ui");
    mine.type = GMR_F64; mine.read_mask = mine.write_mask = GMR_LOCAL | GMR_TRANSPORT;
    gmr_handle_t other = 0;
    CHECK(gmr_register(q.reg, &mine, &other) == GMR_OK);
    gmr_sample_t own{}; own.type = GMR_F64; own.quality = GMR_VALID; own.value.f64 = 21.5; own.received_ms = 1;
    CHECK(gmr_write(q.reg, GMR_LOCAL, other, &own) == GMR_OK);

    const gmr_handle_t pv = find(q.reg, "energy.pv_power"), grid = find(q.reg, "energy.grid_power"), house = find(q.reg, "energy.house_power");
    CHECK(mq(q.a, 100, HB, "1") && mq(q.a, 100, PV, "100") && mq(q.a, 100, GRID, "200"));
    CHECK(read(q.reg, pv, 101).quality == GMR_VALID);

    // Silence: the registry does not know the heartbeat, so only the tick can make the loss visible.
    CHECK(read(q.reg, pv, 10100).quality == GMR_VALID);                  // timeout reached, nobody has looked yet
    q.a.tick(10101);
    gmr_sample_t s = read(q.reg, pv, 10102);
    CHECK(s.quality == GMR_STALE && s.value.f64 == 0.0);
    CHECK(read(q.reg, grid, 10102).quality == GMR_STALE);
    CHECK(read(q.reg, house, 10102).quality == GMR_MISSING);             // never written by the adapter: stays missing
    CHECK(read(q.reg, other, 10102).quality == GMR_VALID && read(q.reg, other, 10102).value.f64 == 21.5);   // not transport data: untouched

    // A heartbeat alone does not bring the values back; they are valid again only when sent again.
    CHECK(mq(q.a, 11000, HB, "2"));
    CHECK(read(q.reg, pv, 11001).quality == GMR_STALE);
    CHECK(mq(q.a, 11002, PV, "300") && read(q.reg, pv, 11003).quality == GMR_VALID && read(q.reg, pv, 11003).value.f64 == 300.0);
    CHECK(read(q.reg, grid, 11003).quality == GMR_STALE);

    // An early tick is harmless and a connection drop is immediate, without waiting for the timeout.
    q.a.tick(11004);
    CHECK(read(q.reg, pv, 11005).quality == GMR_VALID);
    q.a.on_mqtt_connection(11010, false);
    CHECK(read(q.reg, pv, 11011).quality == GMR_STALE && read(q.reg, other, 11011).quality == GMR_VALID);
    CommunicationAdapter idle;
    idle.tick(5);                                                        // a stopped adapter ignores the tick
}

static void held_until_heartbeat(const comm_mapping_t *m) {
    Mqtt q(m);
    const gmr_handle_t pv = find(q.reg, "energy.pv_power");
    // A value before the first heartbeat is not valid for anyone ...
    CHECK(mq(q.a, 40, PV, "3250"));
    CHECK(read(q.reg, pv, 41).quality == GMR_STALE && read(q.reg, pv, 41).value.f64 == 0.0);
    comm_live_data_t d;
    q.a.snapshot(42, &d);
    CHECK(d.signals[0].state == COMM_STATE_STALE && d.source == COMM_SOURCE_NO_DATA);
    // ... the heartbeat that proves the source alive applies it, with the time it was received.
    CHECK(mq(q.a, 50, HB, "1"));
    gmr_sample_t s = read(q.reg, pv, 51);
    CHECK(s.quality == GMR_VALID && s.value.f64 == 3250.0 && s.received_ms == 40);
    // Anything held back before a loss is gone: it cannot come back with a later heartbeat.
    q.a.on_mqtt_connection(60, false);
    q.a.on_mqtt_connection(61, true);
    CHECK(mq(q.a, 62, PV, "4000"));
    q.a.on_mqtt_connection(63, false);
    q.a.on_mqtt_connection(64, true);
    CHECK(mq(q.a, 65, HB, "2"));
    CHECK(read(q.reg, pv, 66).quality == GMR_STALE);
}

static void clock_and_restart(const comm_mapping_t *m) {
    // One 64-bit receive clock: values past 2^32 ms are stored as given.
    {
        Mqtt q(m);
        const uint64_t t = 0x100000000ull + 5;
        q.a.on_mqtt_connection(0xFFFFFFF0ull, true);
        CHECK(mq(q.a, 0xFFFFFFF1ull, HB, "1") && mq(q.a, 0xFFFFFFF2ull, PV, "9"));
        CHECK(mq(q.a, t, HB, "2") && mq(q.a, t, PV, "10"));
        const gmr_sample_t s = read(q.reg, find(q.reg, "energy.pv_power"), t + 1);
        CHECK(s.quality == GMR_VALID && s.received_ms == t && s.value.f64 == 10.0);
    }
    // A clock that runs backwards is refused by the registry: nothing changes, and it is counted.
    {
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 1000, HB, "1") && mq(q.a, 1000, PV, "7"));
        const uint64_t g = versions(q.reg).generation;
        CHECK(!mq(q.a, 900, PV, "8"));                                   // refused by the registry, so never reported as accepted
        CHECK(versions(q.reg).generation == g && read(q.reg, pv, 1001).value.f64 == 7.0);
        const comm_diagnostics_t dg = q.a.diagnostics(1001);
        CHECK(dg.gmr_write_failures == 1 && dg.gmr_last_result == GMR_OUT_OF_ORDER);
        CHECK(mq(q.a, 1001, PV, "9") && read(q.reg, pv, 1002).value.f64 == 9.0);   // and it recovers with the clock
    }
    // Restart: a new adapter has no data until its source proves alive, even over an old registry.
    {
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 10, HB, "1") && mq(q.a, 10, PV, "5") && read(q.reg, pv, 11).quality == GMR_VALID);
        comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, q.reg};
        CHECK(q.a.start(c, 20) == COMM_OK);
        CHECK(read(q.reg, pv, 21).quality == GMR_MISSING);
        CHECK(q.a.start(c, 5) == COMM_ERR_GMR && !q.a.running());     // a clock behind the registry's is refused
    }
}

static void isolation(const comm_mapping_t *m) {
    // Exactly one transport: input for the other writes nothing.
    Mqtt q(m);
    const uint64_t g = versions(q.reg).generation;
    uint8_t f[64], r[16];
    uint16_t b[11];
    bank(1, 1, 100, 100, 0x0007, b);
    const size_t n = fc16(f, 17, 100, b, 11);
    CHECK(q.a.on_rtu_frame(5, f, n, r, sizeof r) == 0 && versions(q.reg).generation == g);
    CHECK(q.a.diagnostics(5).inactive_input_rejected == 1);
    gmr_t *reg = fx_registry(m);
    CommunicationAdapter rtu;
    comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
    CHECK(rtu.start(c, 0) == COMM_OK);
    const uint64_t g2 = versions(reg).generation;
    CHECK(!mq(rtu, 5, PV, "1") && versions(reg).generation == g2);
    // Same data, same registry contents through either transport.
    gmr_t *reg_q = fx_registry(m);
    CommunicationAdapter mqtt;
    comm_config_t cq = {COMM_TRANSPORT_MQTT, m, 10000, reg_q};
    CHECK(mqtt.start(cq, 0) == COMM_OK);
    mqtt.on_mqtt_connection(0, true);
    CHECK(mq(mqtt, 10, HB, "1") && mq(mqtt, 10, PV, "2500") && mq(mqtt, 10, GRID, "-300"));
    const size_t n2 = fc16(f, 17, 100, (bank(1, 1, 2500, -300, 0x0003, b), b), 11);
    CHECK(rtu.on_rtu_frame(10, f, n2, r, sizeof r) == 8);
    for (const char *name : {"energy.pv_power", "energy.grid_power", "energy.house_power", "water.tank_level_pct"}) {
        const gmr_sample_t a = read(reg, find(reg, name), 11), c2 = read(reg_q, find(reg_q, name), 11);
        CHECK(a.quality == c2.quality && a.type == c2.type);
        CHECK(a.quality != GMR_VALID || (a.value.f64 == c2.value.f64 && a.received_ms == c2.received_ms));
    }
}

// The registry's acceptance is part of every transaction: a refused write is neither acknowledged
// nor remembered, and the same input can be sent again.
static void refusal_is_not_acceptance(const comm_mapping_t *m) {
    {   // MQTT
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 1000, HB, "1") && mq(q.a, 1000, PV, "7"));
        const uint32_t accepted = q.a.diagnostics(1000).updates_accepted, rejected = q.a.diagnostics(1000).updates_rejected;
        CHECK(!mq(q.a, 900, PV, "8"));                                   // a clock behind the registry's: refused
        const comm_diagnostics_t d = q.a.diagnostics(1001);
        CHECK(d.updates_accepted == accepted && d.updates_rejected == rejected + 1 && d.gmr_write_failures == 1);
        // What was refused does not come back under a newer receive time with the next message.
        CHECK(mq(q.a, 1002, HB, "2"));
        CHECK(read(q.reg, pv, 1003).value.f64 == 7.0 && read(q.reg, pv, 1003).received_ms == 1000);
        CHECK(mq(q.a, 1003, PV, "9") && read(q.reg, pv, 1004).value.f64 == 9.0);   // the corrected retry is accepted
    }
    {   // a report held for the heartbeat is not remembered either when the registry refused its stale marker
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 1000, HB, "1") && mq(q.a, 1000, PV, "7"));
        q.a.on_mqtt_connection(1001, false);
        q.a.on_mqtt_connection(1002, true);
        CHECK(!mq(q.a, 900, PV, "8"));                                   // not proven alive and refused: nothing is held
        CHECK(mq(q.a, 1100, HB, "2"));
        const gmr_sample_t s = read(q.reg, pv, 1101);
        CHECK(s.quality == GMR_STALE && s.value.f64 == 0.0);
    }
    {   // Modbus RTU
        gmr_t *reg = fx_registry(m);
        CommunicationAdapter a;
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        uint8_t f[64], r[16];
        uint16_t b[11];
        const gmr_handle_t pv = find(reg, "energy.pv_power");
        bank(1, 1, 100, 0, 0x0003, b);
        size_t n = fc16(f, 17, 100, b, 11);
        CHECK(a.on_rtu_frame(100, f, n, r, sizeof r) == 8 && r[1] == 16);
        const uint64_t g = versions(reg).generation;

        bank(2, 2, 555, 0, 0x0003, b);                                   // the next refresh arrives with a clock behind the registry's
        n = fc16(f, 17, 100, b, 11);
        const size_t e = a.on_rtu_frame(50, f, n, r, sizeof r);
        CHECK(e == 5 && r[0] == 17 && r[1] == (16 | 0x80) && r[2] == 4); // server failure, never an acknowledgement
        CHECK(crc16(r, 3) == (uint16_t)(r[3] | (r[4] << 8)));
        CHECK(versions(reg).generation == g && read(reg, pv, 101).value.f64 == 100.0);
        const comm_diagnostics_t d = a.diagnostics(101);
        CHECK(d.gmr_write_failures == 1 && d.updates_accepted == 1 && d.updates_rejected >= 1);
        // The sequence did not advance: the very same commit is accepted once the clock is right.
        CHECK(a.on_rtu_frame(101, f, n, r, sizeof r) == 8 && r[1] == 16);
        CHECK(read(reg, pv, 102).value.f64 == 555.0 && read(reg, pv, 102).received_ms == 101);
        CHECK(a.diagnostics(102).updates_accepted == 2);
        // Now it is a duplicate and writes nothing.
        CHECK(a.on_rtu_frame(103, f, n, r, sizeof r) == 8 && read(reg, pv, 104).received_ms == 101);
    }
}

// Whatever the adapter wrote must not stay valid when it stops, restarts or fails to start:
// nothing would age it out any more (the TTL of the energy entities is none).
static void stop_fails_closed(const comm_mapping_t *m) {
    {
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power"), grid = find(q.reg, "energy.grid_power");
        CHECK(mq(q.a, 10, HB, "1") && mq(q.a, 10, PV, "5"));
        CHECK(read(q.reg, pv, 11).quality == GMR_VALID);
        CHECK(q.a.stop(20));
        const gmr_sample_t s = read(q.reg, pv, 1000000);
        CHECK(s.quality == GMR_STALE && s.received_ms == 20 && s.value.f64 == 0.0);
        CHECK(read(q.reg, grid, 21).quality == GMR_MISSING);             // never written, so left as it was
        CHECK(!q.a.running() && !mq(q.a, 21, PV, "6"));
    }
    {   // a stop with a clock behind the registry's still marks the value stale
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 500, HB, "1") && mq(q.a, 500, PV, "5"));
        CHECK(q.a.stop(100));
        CHECK(read(q.reg, pv, 1000).quality == GMR_STALE);
    }
    {   // a restart that fails leaves nothing valid behind
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 500, HB, "1") && mq(q.a, 500, PV, "5"));
        comm_config_t bad_cfg = {COMM_TRANSPORT_MQTT, m, 10, q.reg};     // heartbeat timeout out of range
        CHECK(q.a.start(bad_cfg, 600) != COMM_OK && !q.a.running());
        CHECK(read(q.reg, pv, 601).quality == GMR_STALE);
    }
    {   // a source loss with a clock behind the registry's is still visible
        Mqtt q(m);
        const gmr_handle_t pv = find(q.reg, "energy.pv_power");
        CHECK(mq(q.a, 500, HB, "1") && mq(q.a, 500, PV, "5"));
        q.a.on_mqtt_connection(100, false);
        CHECK(read(q.reg, pv, 501).quality == GMR_STALE);
        comm_live_data_t d; q.a.snapshot(501, &d);
        CHECK(d.signals[0].state == COMM_STATE_STALE);
    }
}

// The bootstrap registers the whole group or nothing.
static void bootstrap_is_all_or_nothing() {
    gmr_t *r = gmr_create(16);
    gmr_descriptor_t other{};
    std::snprintf(other.name, sizeof other.name, "other.thing");
    std::snprintf(other.display_name, sizeof other.display_name, "Other");
    std::snprintf(other.group, sizeof other.group, "other");
    std::snprintf(other.owner, sizeof other.owner, "test");
    other.type = GMR_F64; other.read_mask = GMR_LOCAL; other.write_mask = GMR_LOCAL;
    other.handle = 3;                                                    // squats on the slot of energy.house_power
    gmr_handle_t h = 0;
    CHECK(gmr_register(r, &other, &h) == GMR_OK && h == 3);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_CONFLICT);
    CHECK(versions(r).count == 1 && versions(r).revision == 1);          // nothing of the group was registered
    gmr_handle_t none = 0;
    CHECK(gmr_find(r, GMR_LOCAL, "energy.pv_power", &none) == GMR_NOT_FOUND);
    gmr_destroy(r);

    r = gmr_create(16);                                                  // an incompatible entity of the same name
    std::snprintf(other.name, sizeof other.name, "energy.house_power");
    other.handle = 3; other.max_age_ms = 777;
    CHECK(gmr_register(r, &other, &h) == GMR_OK);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_CONFLICT && versions(r).count == 1);
    gmr_destroy(r);

    r = gmr_create(2);                                                   // not enough room for the group
    CHECK(comm_gmr_register_mapping(r, comm_production_mapping(), 0) == GMR_CAPACITY && versions(r).count == 0);
    CHECK(comm_gmr_bootstrap_energy(r) == GMR_CAPACITY && versions(r).count == 0);
    gmr_destroy(r);
}

int run_gmr_cases(const comm_mapping_t *m) {
    bad = 0;
    bootstrap_and_policy();
    binding(m);
    values_live_in_the_registry(m);
    one_batch_per_input(m);
    rtu_commit_is_atomic(m);
    source_loss_and_tick(m);
    held_until_heartbeat(m);
    clock_and_restart(m);
    isolation(m);
    refusal_is_not_acceptance(m);
    stop_fails_closed(m);
    bootstrap_is_all_or_nothing();
    return bad;
}
