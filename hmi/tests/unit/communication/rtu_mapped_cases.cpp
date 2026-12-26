// Registry-mapped Modbus operations (#54 B2 / #69): FC03/FC04 reads and FC06/FC16 writes of whole
// typed values, addressed through the registry's physical metadata. Telemetry only, no equipment.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "communication_adapter.h"
#include "communication_wire.h"
#include "fixture_types.h"
#include "communication_gmr.h"
#include "gmr_cabinet.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL rtu_mapped_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
static size_t seal(uint8_t *f, size_t n) { const uint16_t c = crc16(f, n); f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8); return n; }
static size_t read_req(uint8_t *f, uint8_t fc, uint16_t address, uint16_t count) {
    size_t n = 0;
    f[n++] = 17; f[n++] = fc; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = (uint8_t)(count >> 8); f[n++] = (uint8_t)count;
    return seal(f, n);
}
static size_t write16(uint8_t *f, uint16_t address, const uint16_t *regs, int count) {
    size_t n = 0;
    f[n++] = 17; f[n++] = 16; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = 0; f[n++] = (uint8_t)count; f[n++] = (uint8_t)(count * 2);
    for (int i = 0; i < count; i++) { f[n++] = (uint8_t)(regs[i] >> 8); f[n++] = (uint8_t)regs[i]; }
    return seal(f, n);
}
static size_t write06(uint8_t *f, uint16_t address, uint16_t value) {
    size_t n = 0;
    f[n++] = 17; f[n++] = 6; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = (uint8_t)(value >> 8); f[n++] = (uint8_t)value;
    return seal(f, n);
}

enum { TEMP = 200, POWER = 201, ENERGY = 203, FLAG = 205, RO = 206, WO = 207, TTL = 208, PLAIN = 209 };

static gmr_descriptor_t mapped(const char *name, gmr_type_t type, uint16_t address, uint16_t words, gmr_wire_t wire,
                               gmr_word_order_t order = GMR_WORDS_HIGH_FIRST, uint8_t decimals = 0) {
    gmr_descriptor_t d{};
    std::snprintf(d.name, sizeof d.name, "bench.%s", name);
    std::snprintf(d.group, sizeof d.group, "bench");
    std::snprintf(d.owner, sizeof d.owner, "test");
    d.type = type; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_TRANSPORT;
    d.modbus_mapped = true; d.modbus_address = address; d.modbus_words = words;
    d.wire_type = wire; d.word_order = order; d.decimals = decimals;
    return d;
}

struct Bench {
    gmr_t *reg;
    CommunicationAdapter a;
    gmr_handle_t temp = 0, power = 0, energy = 0, flag = 0, ro = 0, wo = 0, ttl = 0;
    explicit Bench(const comm_mapping_t *m, uint32_t hb = 10000, bool live = true) : reg(fx_registry(m)) {
        gmr_descriptor_t d = mapped("temp", GMR_F64, TEMP, 1, GMR_WIRE_S16, GMR_WORDS_HIGH_FIRST, 1);
        d.range_enabled = true; d.min = -50.0; d.max = 150.0;
        CHECK(gmr_register(reg, &d, &temp) == GMR_OK);
        CHECK(gmr_register(reg, &(d = mapped("power", GMR_F64, POWER, 2, GMR_WIRE_S32)), &power) == GMR_OK);
        CHECK(gmr_register(reg, &(d = mapped("energy", GMR_U32, ENERGY, 2, GMR_WIRE_U32, GMR_WORDS_LOW_FIRST)), &energy) == GMR_OK);
        CHECK(gmr_register(reg, &(d = mapped("flag", GMR_BOOL, FLAG, 1, GMR_WIRE_NATIVE)), &flag) == GMR_OK);
        d = mapped("ro", GMR_F64, RO, 1, GMR_WIRE_S16); d.write_mask = GMR_SYSTEM;
        CHECK(gmr_register(reg, &d, &ro) == GMR_OK);
        d = mapped("wo", GMR_F64, WO, 1, GMR_WIRE_S16); d.read_mask = GMR_LOCAL; d.write_mask = GMR_TRANSPORT;
        CHECK(gmr_register(reg, &d, &wo) == GMR_OK);
        d = mapped("ttl", GMR_F64, TTL, 1, GMR_WIRE_S16); d.max_age_ms = 1000;
        CHECK(gmr_register(reg, &d, &ttl) == GMR_OK);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, hb, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        if (live) beat(0, 1);
    }
    // a heartbeat in the current session (FC06 to the bank's heartbeat register); the bank base is 100
    void beat(uint64_t t, uint16_t counter) {
        uint8_t f[16], r[300];
        CHECK(send(t, f, write06(f, 101, counter), r) == 8);
    }
    // a normal answer carries the function code; an exception carries code|0x80 and a reason
    size_t send(uint64_t t, const uint8_t *f, size_t n, uint8_t *r, size_t cap = 300) { return a.on_rtu_frame(t, f, n, r, cap); }
    bool is_exception(const uint8_t *r, size_t n, uint8_t fc, uint8_t code) const {
        return n == 5 && r[0] == 17 && r[1] == (fc | 0x80) && r[2] == code && crc16(r, 3) == (uint16_t)(r[3] | (r[4] << 8));
    }
    gmr_sample_t get(gmr_handle_t h, uint64_t now) const { gmr_sample_t s{}; CHECK(gmr_read(reg, GMR_LOCAL, h, now, &s) == GMR_OK); return s; }
};

static const uint8_t ILLEGAL_ADDRESS = 2, ILLEGAL_VALUE = 3, SERVER_FAILURE = 4;

static void write_then_read(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    // temp 21.5 (raw 215), power -3 (raw 0xFFFF 0xFFFD), energy 70000 (low word first: 0x1170 0x0001), flag 1
    const uint16_t regs[] = {215, 0xFFFF, 0xFFFD, 0x1170, 0x0001, 1};
    size_t n = write16(f, TEMP, regs, 6);
    size_t out = b.send(10, f, n, r);
    CHECK(out == 8 && r[1] == 16 && std::memcmp(r, f, 6) == 0 && crc16(r, 6) == (uint16_t)(r[6] | (r[7] << 8)));   // the echo of a normal answer
    CHECK(b.get(b.temp, 11).value.f64 == 21.5 && b.get(b.power, 11).value.f64 == -3.0);
    CHECK(b.get(b.energy, 11).value.u32 == 70000 && b.get(b.flag, 11).value.boolean == 1);
    CHECK(b.get(b.temp, 11).received_ms == 10 && b.get(b.temp, 11).quality == GMR_VALID);
    // FC03 and FC04 read the same words back, with the same data
    for (uint8_t fc : {3, 4}) {
        n = read_req(f, fc, TEMP, 6);
        out = b.send(12, f, n, r);
        CHECK(out == 5 + 12 && r[0] == 17 && r[1] == fc && r[2] == 12 && crc16(r, out - 2) == (uint16_t)(r[out - 2] | (r[out - 1] << 8)));
        for (int i = 0; i < 6; i++) CHECK((uint16_t)((r[3 + 2 * i] << 8) | r[4 + 2 * i]) == regs[i]);
    }
    // a single entity, and a single word of one
    n = read_req(f, 3, POWER, 2); out = b.send(13, f, n, r);
    CHECK(out == 9 && r[3] == 0xFF && r[4] == 0xFF && r[5] == 0xFF && r[6] == 0xFD);
    // FC06 writes a whole one-word value
    n = write06(f, TEMP, 0xFFEC);                                                      // -2.0
    CHECK(b.send(14, f, n, r) == 8 && r[1] == 6 && b.get(b.temp, 15).value.f64 == -2.0);
    n = write06(f, TEMP, 0);                                                           // a true zero is a value
    CHECK(b.send(16, f, n, r) == 8 && b.get(b.temp, 17).quality == GMR_VALID && b.get(b.temp, 17).value.f64 == 0.0);
    n = read_req(f, 3, TEMP, 1); out = b.send(18, f, n, r);
    CHECK(out == 7 && r[3] == 0 && r[4] == 0);
    const comm_diagnostics_t d = b.a.diagnostics(19);
    CHECK(d.rtu_mapped_writes == 3 && d.rtu_mapped_reads == 4 && d.rtu_exceptions == 0);
}

static void write_only_entity_is_writable_but_not_readable(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    // The writer gets the entity's type and scaling from the lookup itself, without read permission or a policy bypass.
    size_t n = write06(f, WO, 123);
    CHECK(b.send(5, f, n, r) == 8 && r[1] == 6);
    gmr_sample_t s{}; CHECK(gmr_read(b.reg, GMR_LOCAL, b.wo, 6, &s) == GMR_OK && s.quality == GMR_VALID && s.value.f64 == 123.0);
    n = read_req(f, 3, WO, 1);
    CHECK(b.is_exception(r, b.send(7, f, n, r), 3, ILLEGAL_ADDRESS));
}

static void non_valid_is_never_zero(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    size_t n = read_req(f, 3, TEMP, 1), out = b.send(5, f, n, r);                      // never written: missing
    CHECK(b.is_exception(r, out, 3, SERVER_FAILURE));
    n = read_req(f, 4, TEMP, 1); out = b.send(6, f, n, r);
    CHECK(b.is_exception(r, out, 4, SERVER_FAILURE));
    // one non-valid entity fails the whole read, the valid ones are not returned alone
    const uint16_t w[] = {215, 0xFFFF, 0xFFFD};
    n = write16(f, TEMP, w, 3); CHECK(b.send(7, f, n, r) == 8);
    n = read_req(f, 3, TEMP, 5); out = b.send(8, f, n, r);                              // temp, power and the never-written energy
    CHECK(b.is_exception(r, out, 3, SERVER_FAILURE));
    n = read_req(f, 3, TEMP, 3); out = b.send(9, f, n, r);
    CHECK(out == 5 + 6 && r[1] == 3);
    // stale after the entity's own TTL: exception again, never the old number
    const uint16_t t[] = {42};
    n = write16(f, TTL, t, 1); CHECK(b.send(100, f, n, r) == 8);
    n = read_req(f, 3, TTL, 1); out = b.send(1100, f, n, r);                            // exactly at the age: still valid (strict)
    CHECK(out == 7 && r[3] == 0 && r[4] == 42);
    out = b.send(1101, f, n, r);
    CHECK(b.is_exception(r, out, 3, SERVER_FAILURE));
    CHECK(b.a.diagnostics(1102).rtu_unavailable == 4);
    // the quality of a non-valid value is still observable through the registry
    CHECK(b.get(b.ttl, 1101).quality == GMR_STALE);
}

static void whole_values_and_access(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    const uint16_t good[] = {10, 0, 5};
    size_t n = write16(f, TEMP, good, 3); CHECK(b.send(1, f, n, r) == 8);
    const uint64_t gen = [&] { gmr_versions_t v{}; gmr_versions(b.reg, &v); return v.generation; }();
    struct Case { const char *what; uint8_t fc; uint16_t address, count; uint8_t code; } reads[] = {
        {"starts inside a two word value", 3, POWER + 1, 1, ILLEGAL_ADDRESS},
        {"ends inside a two word value", 3, TEMP, 2, ILLEGAL_ADDRESS},
        {"crosses into an unmapped address", 3, PLAIN, 1, ILLEGAL_ADDRESS},
        {"unmapped", 3, 500, 1, ILLEGAL_ADDRESS},
        {"write-only for the transport (not readable)", 3, WO, 1, ILLEGAL_ADDRESS},
        {"count zero", 3, TEMP, 0, ILLEGAL_VALUE},
        {"count over the Modbus limit", 4, TEMP, 126, ILLEGAL_VALUE},
        {"a long span that runs into unmapped addresses", 3, TEMP, 125, ILLEGAL_ADDRESS},
    };
    for (const Case &c : reads) {
        n = read_req(f, c.fc, c.address, c.count);
        const size_t out = b.send(2, f, n, r);
        if (!(b.is_exception(r, out, c.fc, c.code))) { std::fprintf(stderr, "read case failed: %s (out=%zu)\n", c.what, out); bad++; }
    }
    // writes: nothing changes on any refusal
    const uint16_t half[] = {0xFFFF};
    n = write16(f, POWER, half, 1); CHECK(b.is_exception(r, b.send(3, f, n, r), 16, ILLEGAL_ADDRESS));          // half of a two word value
    n = write06(f, POWER, 5);       CHECK(b.is_exception(r, b.send(3, f, n, r), 6, ILLEGAL_ADDRESS));           // FC06 cannot write a two word value
    n = write06(f, RO, 5);          CHECK(b.is_exception(r, b.send(3, f, n, r), 6, ILLEGAL_ADDRESS));           // not writable by the transport
    n = write06(f, 500, 5);         CHECK(b.is_exception(r, b.send(3, f, n, r), 6, ILLEGAL_ADDRESS));
    const uint16_t span[] = {5, 0, 0, 0, 0, 1, 7, 7};
    n = write16(f, TEMP, span, 8);  CHECK(b.is_exception(r, b.send(3, f, n, r), 16, ILLEGAL_ADDRESS));          // reaches the read-only word (RO)
    // value errors are IllegalValue, and a later bad value stops the whole batch
    const uint16_t flag2[] = {5, 0, 5, 0, 0, 2};
    n = write16(f, TEMP, flag2, 6); CHECK(b.is_exception(r, b.send(4, f, n, r), 16, ILLEGAL_VALUE));            // flag = 2 is not a boolean
    const uint16_t range[] = {2000};
    n = write16(f, TEMP, range, 1); CHECK(b.is_exception(r, b.send(5, f, n, r), 16, ILLEGAL_VALUE));            // 200.0 is above the descriptor range of 150
    const uint16_t edge[] = {1500};
    n = write16(f, TEMP, edge, 1);  CHECK(b.send(6, f, n, r) == 8 && b.get(b.temp, 7).value.f64 == 150.0);      // the range edge is valid
    const uint16_t low[] = {0xFE0C};
    n = write16(f, TEMP, low, 1);   CHECK(b.send(8, f, n, r) == 8 && b.get(b.temp, 9).value.f64 == -50.0);
    const uint16_t under[] = {0xFE0B};
    n = write16(f, TEMP, under, 1); CHECK(b.is_exception(r, b.send(10, f, n, r), 16, ILLEGAL_VALUE));
    // nothing but the two accepted writes ever reached the registry
    gmr_versions_t v{}; gmr_versions(b.reg, &v);
    CHECK(v.generation == gen + 2);
    CHECK(b.get(b.power, 11).value.f64 == 5.0 && b.get(b.flag, 11).quality == GMR_MISSING && b.get(b.energy, 11).quality == GMR_MISSING);
    const comm_diagnostics_t d = b.a.diagnostics(11);
    CHECK(d.rtu_access_denied == 11 && d.rtu_write_rejected == 3);
    CHECK(d.gmr_write_failures == 0);
}

static void bad_frames_and_legacy(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    // legacy bank traffic is untouched by mapped entities
    const uint16_t bank[] = {1, 1, 0x0003, 0, 2500, 0, 0, 0, 0, 0, 1};
    size_t n = write16(f, 100, bank, 11);
    CHECK(b.send(1, f, n, r) == 8 && b.get(0 + 1, 2).value.f64 == 2500.0);
    // FC03 into the legacy window is not served (it holds no readable values), and a request that straddles it is refused
    n = read_req(f, 3, 100, 2);  CHECK(b.is_exception(r, b.send(2, f, n, r), 3, ILLEGAL_ADDRESS));
    n = read_req(f, 3, 109, 4);  CHECK(b.is_exception(r, b.send(2, f, n, r), 3, ILLEGAL_ADDRESS));
    const uint16_t straddle[] = {1, 2, 3};
    n = write16(f, 109, straddle, 3); CHECK(b.is_exception(r, b.send(2, f, n, r), 16, ILLEGAL_ADDRESS));
    // bad length, CRC, other slave, broadcast, too small a reply buffer
    n = read_req(f, 3, TEMP, 1);
    uint8_t g[16]; std::memcpy(g, f, n); g[n - 1] ^= 1;
    CHECK(b.send(3, g, n, r) == 0);
    CHECK(b.send(3, f, n - 1, r) == 0);
    std::memcpy(g, f, n); g[0] = 18; const uint16_t c = crc16(g, 6); g[6] = (uint8_t)c; g[7] = (uint8_t)(c >> 8);
    CHECK(b.send(3, g, n, r) == 0);
    std::memcpy(g, f, n); g[0] = 0; const uint16_t c0 = crc16(g, 6); g[6] = (uint8_t)c0; g[7] = (uint8_t)(c0 >> 8);
    CHECK(b.send(3, g, n, r) == 0);                                               // a broadcast is never answered
    const uint16_t w1[] = {5};
    n = write16(f, TEMP, w1, 1); CHECK(b.send(4, f, n, r) == 8);
    n = read_req(f, 3, TEMP, 1);
    CHECK(b.send(5, f, n, r, 7) == 0);                                            // cannot even answer: not served
    // an unsupported function stays an exception 1
    f[1] = 5; n = seal(f, 6);
    CHECK(b.is_exception(r, b.send(6, f, n, r), 5, 1));
}

static void producer_paths_stay_separate(const comm_mapping_t *m) {
    // An entity the legacy bank feeds has exactly one producer path: mapped writes to it are refused.
    gmr_t *reg = gmr_create(32);
    for (int i = 0; i < m->signal_count; i++) {
        const comm_signal_def_t &s = m->signals[i];
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "%s.%s", s.group, s.id);
        std::snprintf(d.group, sizeof d.group, "%s", s.group);
        std::snprintf(d.owner, sizeof d.owner, "communication");
        d.type = s.type == COMM_SIGNAL_BOOL ? GMR_BOOL : GMR_F64;
        d.read_mask = GMR_LOCAL | GMR_TRANSPORT | GMR_SIMULATOR | GMR_SYSTEM; d.write_mask = GMR_TRANSPORT;
        d.max_age_ms = s.max_age_ms; d.range_enabled = s.type != COMM_SIGNAL_BOOL; d.min = s.min; d.max = s.max;
        d.handle = (gmr_handle_t)(i + 1);
        if (i == 0) { d.modbus_mapped = true; d.modbus_address = 300; d.modbus_words = 2; d.wire_type = GMR_WIRE_S32; }
        gmr_handle_t h = 0;
        CHECK(gmr_register(reg, &d, &h) == GMR_OK);
    }
    CommunicationAdapter a;
    comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
    CHECK(a.start(c, 0) == COMM_OK);
    uint8_t f[80], r[300];
    const uint16_t w[] = {0, 9};
    size_t n = write16(f, 300, w, 2), out = a.on_rtu_frame(1, f, n, r, sizeof r);
    CHECK(out == 5 && r[1] == (16 | 0x80) && r[2] == ILLEGAL_ADDRESS);
    gmr_sample_t s{}; CHECK(gmr_read(reg, GMR_SYSTEM, 1, 2, &s) == GMR_OK && s.quality == GMR_MISSING);
    CHECK(a.diagnostics(2).rtu_access_denied == 1);
    // and a mapping that overlaps the legacy bank window is a configuration conflict at start
    gmr_t *clash = fx_registry(m);
    gmr_descriptor_t d = mapped("clash", GMR_F64, 105, 1, GMR_WIRE_S16);
    gmr_handle_t h = 0;
    CHECK(gmr_register(clash, &d, &h) == GMR_OK);
    CommunicationAdapter b;
    comm_config_t cc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, clash};
    CHECK(b.start(cc, 0) == COMM_ERR_LAYOUT && !b.running());
    // MQTT does not care about physical mappings
    CommunicationAdapter q;
    comm_config_t qc = {COMM_TRANSPORT_MQTT, m, 10000, clash};
    CHECK(q.start(qc, 0) == COMM_OK);
    gmr_destroy(reg);
}

static void source_loss_invalidates_mapped_values(const comm_mapping_t *m) {
    Bench b(m, 5000);
    uint8_t f[80], r[300];
    const uint16_t w[] = {215, 0, 0, 0, 0, 1};
    size_t n = write16(f, TEMP, w, 6); CHECK(b.send(10, f, n, r) == 8);
    const uint16_t bank[] = {1, 1, 0x0003, 0, 2500, 0, 0, 0, 0, 0, 1};
    n = write16(f, 100, bank, 11); CHECK(b.send(11, f, n, r) == 8);                 // the heartbeat proves the source alive
    CHECK(b.get(b.temp, 12).quality == GMR_VALID);
    b.a.tick(11 + 5001);                                                           // heartbeat timeout
    CHECK(b.get(b.temp, 6000).quality == GMR_STALE && b.get(b.flag, 6000).quality == GMR_STALE);
    n = read_req(f, 3, TEMP, 1);
    CHECK(b.is_exception(r, b.send(6001, f, n, r), 3, SERVER_FAILURE));            // stale is never a number
    // stop marks mapped values stale as well
    Bench c(m);
    n = write16(f, TEMP, w, 6); CHECK(c.send(10, f, n, r) == 8);
    CHECK(c.a.stop(20) && c.get(c.temp, 21).quality == GMR_STALE && c.get(c.energy, 21).quality == GMR_STALE);
}

static void refused_by_the_registry_is_not_acknowledged(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    size_t n = write06(f, TEMP, 100);
    CHECK(b.send(30, f, n, r) == 8 && b.get(b.temp, 31).value.f64 == 10.0);
    n = write06(f, TEMP, 200);
    CHECK(b.is_exception(r, b.send(20, f, n, r), 6, SERVER_FAILURE));                // a clock behind the registry's: refused, never echoed
    CHECK(b.get(b.temp, 31).value.f64 == 10.0 && b.get(b.temp, 31).received_ms == 30);
    comm_diagnostics_t d = b.a.diagnostics(31);
    CHECK(d.gmr_write_failures == 1 && d.gmr_last_result == GMR_OUT_OF_ORDER && d.rtu_mapped_writes == 1 && d.updates_rejected == 1);
    CHECK(b.send(31, f, n, r) == 8 && b.get(b.temp, 32).value.f64 == 20.0);          // the same frame is accepted once the clock is right
}

static void mapped_writes_need_a_live_session(const comm_mapping_t *m) {
    uint8_t f[80], r[300];
    const uint16_t t1[] = {215};
    // 1. no heartbeat yet: refused (exception 6), nothing reaches the registry, nothing is acknowledged
    Bench b(m, 5000, false);
    gmr_versions_t v0{}; gmr_versions(b.reg, &v0);
    size_t n = write16(f, TEMP, t1, 1);
    CHECK(b.is_exception(r, b.send(10, f, n, r), 16, 6));
    n = write06(f, TTL, 7);
    CHECK(b.is_exception(r, b.send(10, f, n, r), 6, 6));
    gmr_versions_t v1{}; gmr_versions(b.reg, &v1);
    CHECK(v1.generation == v0.generation && b.get(b.temp, 11).quality == GMR_MISSING && b.get(b.ttl, 11).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(11).rtu_source_not_alive == 2 && b.a.diagnostics(11).rtu_mapped_writes == 0);
    // 2. a heartbeat makes the session live: the same write is accepted and valid (also with a TTL of 0 = no age limit)
    b.beat(20, 1);
    n = write16(f, TEMP, t1, 1);
    CHECK(b.send(21, f, n, r) == 8 && b.get(b.temp, 22).quality == GMR_VALID && b.get(b.temp, 22).value.f64 == 21.5);
    // 3. loss (heartbeat timeout): the value turns stale and a later mapped write is refused again
    b.a.tick(20 + 5001);
    CHECK(b.get(b.temp, 6000).quality == GMR_STALE);
    n = write16(f, TEMP, t1, 1);
    CHECK(b.is_exception(r, b.send(6001, f, n, r), 16, 6));
    CHECK(b.get(b.temp, 6002).quality == GMR_STALE);
    // 4. a repeated heartbeat counter proves nothing (repeat), and a new heartbeat alone revives no old value
    b.beat(6003, 1);
    n = write16(f, TEMP, t1, 1);
    CHECK(b.is_exception(r, b.send(6004, f, n, r), 16, 6));
    b.beat(6005, 2);
    CHECK(b.get(b.temp, 6006).quality == GMR_STALE);
    n = read_req(f, 3, TEMP, 1);
    CHECK(b.is_exception(r, b.send(6007, f, n, r), 3, SERVER_FAILURE));
    // 5. the reconnected source sends its values again: fresh and valid
    n = write16(f, TEMP, t1, 1);
    CHECK(b.send(6008, f, n, r) == 8 && b.get(b.temp, 6009).quality == GMR_VALID);
    // 6. stop: values go stale, and nothing is served or written afterwards
    CHECK(b.a.stop(6010) && b.get(b.temp, 6011).quality == GMR_STALE);
    n = write16(f, TEMP, t1, 1);
    CHECK(b.send(6012, f, n, r) == 0 && b.get(b.temp, 6013).quality == GMR_STALE);
}

static void spans_never_wrap_the_address_space(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    gmr_descriptor_t d = mapped("first", GMR_F64, 0, 1, GMR_WIRE_S16);
    gmr_handle_t lo = 0, hi = 0;
    CHECK(gmr_register(b.reg, &d, &lo) == GMR_OK);
    d = mapped("last", GMR_F64, 65535, 1, GMR_WIRE_S16);
    CHECK(gmr_register(b.reg, &d, &hi) == GMR_OK);
    // both ends are individually reachable
    const uint16_t one[] = {3};
    size_t n = write16(f, 0, one, 1);     CHECK(b.send(5, f, n, r) == 8);
    n = write06(f, 65535, 4);             CHECK(b.send(6, f, n, r) == 8);
    n = read_req(f, 3, 65535, 1);         CHECK(b.send(7, f, n, r) == 7 && r[4] == 4);
    gmr_versions_t v0{}; gmr_versions(b.reg, &v0);
    const gmr_sample_t lo0 = b.get(lo, 8), hi0 = b.get(hi, 8);
    // a span from 65535 over the end to 0 is refused whole: reads, and the multi-register write mutates nothing
    for (uint8_t fc : {3, 4}) {
        n = read_req(f, fc, 65535, 2);    CHECK(b.is_exception(r, b.send(9, f, n, r), fc, ILLEGAL_ADDRESS));
    }
    const uint16_t wrap[] = {9, 9};
    n = write16(f, 65535, wrap, 2);       CHECK(b.is_exception(r, b.send(9, f, n, r), 16, ILLEGAL_ADDRESS));
    n = write16(f, 65534, wrap, 2);       CHECK(b.is_exception(r, b.send(9, f, n, r), 16, ILLEGAL_ADDRESS));   // 65534 is unmapped
    gmr_versions_t v1{}; gmr_versions(b.reg, &v1);
    CHECK(v1.generation == v0.generation);
    CHECK(b.get(lo, 10).value.f64 == lo0.value.f64 && b.get(hi, 10).value.f64 == hi0.value.f64 && hi0.value.f64 == 4.0);
    CHECK(b.get(lo, 10).received_ms == lo0.received_ms && b.get(hi, 10).received_ms == hi0.received_ms);
    // a count that would pass the end of the 16-bit space is also refused when it starts earlier
    n = read_req(f, 3, 65530, 10);        CHECK(b.is_exception(r, b.send(9, f, n, r), 3, ILLEGAL_ADDRESS));
}

static void entities_added_while_running_cannot_reach_the_legacy_window(const comm_mapping_t *m) {
    Bench b(m);
    uint8_t f[80], r[300];
    // The directory may change at run time. A mapped entity that lands in or across the legacy window is
    // unreachable through the mapped path (window never served): reads and straddling writes are refused, and a
    // write inside the window is a plain bank write that does not touch the entity.
    gmr_descriptor_t d = mapped("late_inside", GMR_F64, 105, 1, GMR_WIRE_S16);
    gmr_handle_t in = 0, across = 0;
    CHECK(gmr_register(b.reg, &d, &in) == GMR_OK);
    d = mapped("late_across", GMR_F64, 99, 2, GMR_WIRE_S32);
    CHECK(gmr_register(b.reg, &d, &across) == GMR_OK);
    const uint16_t v[] = {1, 0};
    size_t n = write16(f, 105, v, 1);   CHECK(b.send(5, f, n, r) == 8);   // a bank write: the legacy path, never the mapped entity
    n = write16(f, 99, v, 2);           CHECK(b.is_exception(r, b.send(5, f, n, r), 16, ILLEGAL_ADDRESS));
    n = read_req(f, 3, 99, 2);          CHECK(b.is_exception(r, b.send(5, f, n, r), 3, ILLEGAL_ADDRESS));
    CHECK(b.get(in, 6).quality == GMR_MISSING && b.get(across, 6).quality == GMR_MISSING);
}

static void cabinet_snapshot(const comm_mapping_t *m) {
    gmr_t *reg=gmr_global();
    CHECK(comm_gmr_register_mapping(reg,m,1)==GMR_OK);
    CHECK(gmr_cabinet_start(reg,17,0));
    CommunicationAdapter a;
    comm_config_t cfg={COMM_TRANSPORT_MODBUS_RTU,m,1000,reg};
    CHECK(a.start(cfg,0)==COMM_OK);
    gmr_cabinet_view_t v{};
    v.flags=1; v.ids[0]=78; v.ids[3]=78; v.map_id=42;
    CHECK(gmr_cabinet_publish(&v,10));
    uint8_t f[80],r[80];
    auto send=[&](uint64_t t,size_t n){return a.on_rtu_frame(t,f,n,r,sizeof r);};
    CHECK(send(10,read_req(f,3,2000,2))==9 && r[6]==1);
    CHECK(send(10,read_req(f,3,2000,20))==45 && r[2]==40 && r[24]==78 && r[30]==78);
    uint16_t words[20]={};
    for(unsigned i=0;i<8;i++)words[i]=uint16_t(r[7+2*i]<<8|r[8+2*i]);
    words[8]=words[9]=9;
    for(int i=10;i<20;i++)words[i]=(i==10||i==13)?20:UINT16_MAX;
    CHECK(send(10,write16(f,2020,words,20))==5 && r[2]==6); // no source heartbeat
    CHECK(send(11,write06(f,101,1))==8);
    CHECK(send(12,read_req(f,4,2000,20))==5 && r[2]==2);
    CHECK(send(12,read_req(f,3,2020,20))==5 && r[2]==2);
    CHECK(send(12,write06(f,2028,9))==5 && r[2]==2);
    CHECK(send(12,write16(f,2000,words,20))==5 && r[2]==2);
    CHECK(send(12,write16(f,2020,words,19))==5 && r[2]==2);
    CHECK(send(13,write16(f,2020,words,20))==8 && r[1]==16);
    CHECK(send(14,write16(f,2020,words,20))==5 && r[2]==3);
    gmr_cabinet_output_t out{};
    CHECK(gmr_cabinet_sample(14,&out) && out.on==9 && out.valid==9 && out.age_ms[0]==24);
    a.tick(1100);
    CHECK(gmr_cabinet_sample(1100,&out) && !out.valid);
    CHECK(send(1101,write06(f,101,2))==8);
    CHECK(send(1102,write16(f,2020,words,20))==5 && r[2]==3);
    CHECK(a.stop(1103));
}

int run_rtu_mapped_cases(const comm_mapping_t *m) {
    bad = 0;
    write_then_read(m);
    write_only_entity_is_writable_but_not_readable(m);
    non_valid_is_never_zero(m);
    whole_values_and_access(m);
    bad_frames_and_legacy(m);
    producer_paths_stay_separate(m);
    source_loss_invalidates_mapped_values(m);
    refused_by_the_registry_is_not_acknowledged(m);
    mapped_writes_need_a_live_session(m);
    spans_never_wrap_the_address_space(m);
    entities_added_while_running_cannot_reach_the_legacy_window(m);
    cabinet_snapshot(m);
    return bad;
}
