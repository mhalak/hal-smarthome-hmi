// Transport parity for registry operations: the checked-in fixture registry_ops_parity.json is executed through the
// mapped Modbus RTU operations (#69) and the MQTT named operations (#70), each on its OWN registry. Every step must
// give the same result class and the same registers/text, and both registries must end with identical typed values.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "communication_gmr.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL parity_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
static size_t seal(uint8_t *f, size_t n) { const uint16_t c = crc16(f, n); f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8); return n; }

// Each transport gets its own registry, owned (and destroyed) here.
static gmr_t *make_registry(const comm_mapping_t *m) {
    gmr_t *reg = gmr_create(32);
    CHECK(reg != nullptr);
    if (!reg) return nullptr;
    CHECK(comm_gmr_register_mapping(reg, m, 1) == GMR_OK);
    for (int i = 0; i < PX_ENTITY_COUNT; i++) {
        const PxEntity &e = px_entities[i];
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "%s", e.name);
        std::snprintf(d.group, sizeof d.group, "parity");
        std::snprintf(d.owner, sizeof d.owner, "test");
        d.type = e.type;
        d.read_mask = GMR_LOCAL | GMR_TRANSPORT;
        d.write_mask = e.writable ? (GMR_LOCAL | GMR_TRANSPORT) : GMR_LOCAL;
        d.range_enabled = e.has_range; d.min = e.min; d.max = e.max;
        d.modbus_mapped = true; d.modbus_address = (uint16_t)e.address; d.modbus_words = (uint16_t)e.words;
        d.wire_type = e.wire; d.word_order = e.order; d.decimals = (uint8_t)e.decimals;
        gmr_handle_t h = 0;
        CHECK(gmr_register(reg, &d, &h) == GMR_OK);
    }
    return reg;
}

static const char *class_name(PxResult r) {
    switch (r) { case PX_OK: return "ok"; case PX_RANGE: return "range"; case PX_UNAVAILABLE: return "unavailable"; case PX_DENIED: return "denied"; default: return "unknown"; }
}

// RTU: returns the result class; for a read fills regs.
static PxResult rtu_step(CommunicationAdapter &a, const comm_mapping_t *m, uint64_t t, const PxStep &s, uint16_t *regs_out) {
    const int address = s.entity >= 0 ? px_entities[s.entity].address : s.address;
    const int words = s.entity >= 0 ? px_entities[s.entity].words : (s.reg_count ? s.reg_count : 1);
    uint8_t f[40], r[300];
    size_t n = 0;
    f[n++] = (uint8_t)m->rtu_slave_address;
    if (s.op == 0) {
        f[n++] = 16; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = 0; f[n++] = (uint8_t)s.reg_count; f[n++] = (uint8_t)(s.reg_count * 2);
        for (int i = 0; i < s.reg_count; i++) { f[n++] = (uint8_t)(s.regs[i] >> 8); f[n++] = (uint8_t)s.regs[i]; }
    } else {
        f[n++] = 3; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = 0; f[n++] = (uint8_t)words;
    }
    n = seal(f, n);
    const size_t out = a.on_rtu_frame(t, f, n, r, sizeof r);
    if (out == 5 && (r[1] & 0x80)) {
        switch (r[2]) { case 3: return PX_RANGE; case 4: return PX_UNAVAILABLE; case 2: return PX_UNKNOWN; default: return PX_DENIED; }   // 2 is "denied or unknown"
    }
    if (s.op == 0) { CHECK(out == 8 && r[1] == 16); return out == 8 ? PX_OK : PX_DENIED; }
    CHECK(out == (size_t)(5 + 2 * words) && r[1] == 3);
    for (int i = 0; i < words && out == (size_t)(5 + 2 * words); i++) regs_out[i] = (uint16_t)((r[3 + 2 * i] << 8) | r[4 + 2 * i]);
    return PX_OK;
}

enum { PX_NO_REPLY = 100 };

// MQTT: returns the result class (denied and unknown stay distinct) or PX_NO_REPLY; for a read fills `text`.
// Checks the exact reply topic, the verb-specific success form and the "accepted" result of a write.
static int mqtt_step(CommunicationAdapter &a, uint64_t t, const char *entity_name, uint64_t *seq, const PxStep &s, std::string *text) {
    const std::string base = std::string(px_prefix) + "/" + entity_name + "/";
    const std::string id = s.op == 0 ? std::to_string(++*seq) : "r";
    const std::string body = "v1;" + id + (s.op == 0 ? std::string(";") + s.text : std::string());
    const bool accepted = a.on_mqtt_message(t, (base + (s.op == 0 ? "set" : "read")).c_str(), (const uint8_t *)body.data(), body.size(), false);
    comm_mqtt_reply_t r{};
    if (!a.take_mqtt_reply(&r)) { CHECK(!"a request must produce a reply"); return PX_NO_REPLY; }
    if (r.length == 0 || r.length >= sizeof r.payload || r.length != std::strlen(r.payload)) { CHECK(!"reply length"); return PX_NO_REPLY; }
    const std::string reply(r.payload, r.length), topic(r.topic);
    const std::string head = "v1;" + id + ";";
    if (reply.compare(0, head.size(), head) != 0) { CHECK(!"reply must echo the request id"); return PX_NO_REPLY; }
    const std::string rest = reply.substr(head.size());
    if (rest.compare(0, 4, "err;") == 0) {
        CHECK(topic == base + "ack");                         // every error goes to the ack topic
        CHECK(!accepted);
        const std::string e = rest.substr(4);
        if (e == "range") return PX_RANGE;
        if (e == "unavailable") return PX_UNAVAILABLE;
        if (e == "unknown") return PX_UNKNOWN;
        if (e == "denied") return PX_DENIED;
        CHECK(!"unexpected error code");
        return PX_NO_REPLY;
    }
    if (s.op == 0) {                                           // a successful write is exactly "ok" on the ack topic, and accepted
        CHECK(rest == "ok" && topic == base + "ack" && accepted);
        return rest == "ok" ? (int)PX_OK : (int)PX_NO_REPLY;
    }
    CHECK(rest != "ok" && topic == base + "state" && !accepted);   // a successful read is a value on the state topic
    *text = rest;
    return PX_OK;
}

int run_parity_cases(const comm_mapping_t *m) {
    bad = 0;
    gmr_t *rtu_reg = make_registry(m), *mqtt_reg = make_registry(m);
    if (!rtu_reg || !mqtt_reg) { gmr_destroy(rtu_reg); gmr_destroy(mqtt_reg); return bad; }
    CommunicationAdapter rtu, mqtt;
    comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, rtu_reg}, mc = {COMM_TRANSPORT_MQTT, m, 10000, mqtt_reg};
    CHECK(mqtt.set_named_mqtt_prefix(px_prefix) == COMM_OK);
    CHECK(rtu.start(rc, 0) == COMM_OK && mqtt.start(mc, 0) == COMM_OK);
    mqtt.on_mqtt_connection(0, true);
    {   // both sources are alive in their own way: an RTU heartbeat register, an MQTT heartbeat topic
        uint8_t f[16], r[300];
        size_t n = 0;
        f[n++] = (uint8_t)m->rtu_slave_address; f[n++] = 6;
        const int hb = m->rtu_bank_base + 1;
        f[n++] = (uint8_t)(hb >> 8); f[n++] = (uint8_t)hb; f[n++] = 0; f[n++] = 1;
        CHECK(rtu.on_rtu_frame(0, f, seal(f, n), r, sizeof r) == 8);
        CHECK(mqtt.on_mqtt_message(0, m->mqtt_heartbeat_topic, (const uint8_t *)"1", 1, false));
    }
    uint64_t seq = 0;
    for (int i = 0; i < PX_STEP_COUNT; i++) {
        const PxStep &s = px_steps[i];
        const uint64_t t = 10 + (uint64_t)i;
        const char *name = s.entity >= 0 ? px_entities[s.entity].name : "parity.ghost";
        uint16_t regs[4] = {0, 0, 0, 0};
        std::string text;
        const PxResult rr = rtu_step(rtu, m, t, s, regs);
        const int mr = mqtt_step(mqtt, t, name, &seq, s, &text);
        const bool address_class = s.result == PX_DENIED || s.result == PX_UNKNOWN;   // RTU has one code (2) for both
        const bool rtu_ok = address_class ? (rr == PX_UNKNOWN) : rr == s.result;
        if (!rtu_ok || mr != s.result) {
            std::fprintf(stderr, "FAIL parity step %d (%s %s): expected %s, rtu=%s mqtt=%s\n", i, s.op == 0 ? "set" : "read", name,
                         class_name(s.result), class_name(rr), mr == PX_NO_REPLY ? "no reply" : class_name((PxResult)mr));
            bad++;
        }
        if (s.op == 1 && s.result == PX_OK && mr == PX_OK) {
            CHECK(text == s.text);
            for (int w = 0; w < s.reg_count; w++) CHECK(regs[w] == s.regs[w]);
        }
    }
    // Both registries must hold identical typed values (bit for bit) at the end.
    for (int i = 0; i < PX_ENTITY_COUNT; i++) {
        gmr_handle_t hr = 0, hm = 0;
        CHECK(gmr_find(rtu_reg, GMR_LOCAL, px_entities[i].name, &hr) == GMR_OK && gmr_find(mqtt_reg, GMR_LOCAL, px_entities[i].name, &hm) == GMR_OK);
        gmr_sample_t a{}, b{};
        CHECK(gmr_read(rtu_reg, GMR_LOCAL, hr, 1000, &a) == GMR_OK && gmr_read(mqtt_reg, GMR_LOCAL, hm, 1000, &b) == GMR_OK);
        CHECK(a.quality == b.quality && a.type == b.type);
        CHECK(std::memcmp(&a.value, &b.value, sizeof a.value) == 0);
    }
    // Stop both adapters first (they mark what they wrote stale), then release their separate registries.
    CHECK(rtu.stop(2000) && mqtt.stop(2000));
    gmr_destroy(rtu_reg);
    gmr_destroy(mqtt_reg);
    return bad;
}
