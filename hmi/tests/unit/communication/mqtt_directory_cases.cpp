// MQTT directory (#71): <prefix>/_dir/page and <prefix>/_dir/field, read-only discovery over gmr_directory_page.
// One request, one bounded reply (the 64 byte reply buffer is unchanged); the client walks the directory by cursor.
// Telemetry discovery only: nothing here writes, provisions or controls equipment.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "communication_adapter.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL mqtt_directory_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static const char *PFX = "bench/hmi";

static std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t semi = s.find(';', at);
        if (semi == std::string::npos) { out.push_back(s.substr(at)); return out; }
        out.push_back(s.substr(at, semi - at));
        at = semi + 1;
    }
}

struct Bench {
    gmr_t *reg;
    CommunicationAdapter a;
    const comm_mapping_t *m;
    char topic_buf[COMM_MQTT_REPLY_TOPIC_MAX] = {};   // a plain buffer: no heap member in the bench
    bool accepted = false;
    std::string topic() const { return topic_buf; }
    explicit Bench(const comm_mapping_t *map, const char *prefix = PFX, bool connect = true) : reg(fx_registry(map)), m(map) {
        CHECK(a.set_named_mqtt_prefix(prefix) == COMM_OK);
        comm_config_t c = {COMM_TRANSPORT_MQTT, map, 10000, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        if (connect) a.on_mqtt_connection(0, true);
    }
    gmr_handle_t add(const char *name, gmr_type_t type, uint32_t read, uint32_t write, const char *display = "", const char *unit = "",
                     bool mapped = false, uint16_t address = 0, uint16_t words = 0, gmr_wire_t wire = GMR_WIRE_NATIVE,
                     gmr_word_order_t order = GMR_WORDS_HIGH_FIRST, uint8_t decimals = 0, uint32_t max_age = 0) {
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "%s", name);
        std::snprintf(d.display_name, sizeof d.display_name, "%s", display);
        std::snprintf(d.unit, sizeof d.unit, "%s", unit);
        std::snprintf(d.group, sizeof d.group, "dir");
        std::snprintf(d.owner, sizeof d.owner, "test");
        d.type = type; d.read_mask = read; d.write_mask = write; d.max_age_ms = max_age;
        d.modbus_mapped = mapped; d.modbus_address = address; d.modbus_words = words;
        d.wire_type = wire; d.word_order = order; d.decimals = decimals;
        gmr_handle_t h = 0;
        CHECK(gmr_register(reg, &d, &h) == GMR_OK);
        return h;
    }
    void put(gmr_handle_t h, double v, uint64_t t) {
        gmr_sample_t s{};
        s.type = GMR_F64; s.quality = GMR_VALID; s.value.f64 = v; s.received_ms = t;
        CHECK(gmr_write(reg, GMR_LOCAL, h, &s) == GMR_OK);
    }
    uint64_t revision() const { gmr_versions_t v{}; CHECK(gmr_versions(reg, &v) == GMR_OK); return v.revision; }
    // One request; returns the reply payload ("" when none) and keeps the reply topic.
    std::string req(uint64_t t, const char *leaf, const std::string &body, bool retained = false) {
        const std::string tp = std::string(PFX) + "/_dir/" + leaf;
        accepted = a.on_mqtt_message(t, tp.c_str(), (const uint8_t *)body.data(), body.size(), retained);
        comm_mqtt_reply_t r;
        if (!a.take_mqtt_reply(&r)) { topic_buf[0] = 0; return ""; }
        CHECK(r.length == std::strlen(r.payload) && r.length < COMM_MQTT_REPLY_PAYLOAD_MAX);
        std::memcpy(topic_buf, r.topic, sizeof topic_buf);
        return std::string(r.payload, r.length);
    }
    std::string page(uint64_t t, const std::string &id, unsigned long after, uint64_t rev) {
        return req(t, "page", "v1;" + id + ";" + std::to_string(after) + ";" + std::to_string((unsigned long long)rev));
    }
    std::string field(uint64_t t, const std::string &id, uint64_t rev, unsigned long handle, const char *f, unsigned long offset) {
        return req(t, "field", "v1;" + id + ";" + std::to_string((unsigned long long)rev) + ";" + std::to_string(handle) + ";" + f + ";" + std::to_string(offset));
    }
};

struct Row { std::string id; uint64_t rev; unsigned handle, type, access, quality, nlen, dlen, ulen, more; };
static bool parse_row(const std::string &reply, Row *r) {
    const std::vector<std::string> f = split(reply);
    if (f.size() != 11 || f[0] != "v1") return false;
    r->id = f[1];
    r->rev = std::strtoull(f[2].c_str(), nullptr, 10);
    unsigned *dst[] = {&r->handle, &r->type, &r->access, &r->quality, &r->nlen, &r->dlen, &r->ulen, &r->more};
    for (int i = 0; i < 8; i++) *dst[i] = (unsigned)std::strtoul(f[3 + i].c_str(), nullptr, 10);
    return true;
}

static std::vector<gmr_handle_t> readable(Bench &b) {
    gmr_versions_t v{};
    CHECK(gmr_versions(b.reg, &v) == GMR_OK);
    std::vector<gmr_handle_t> out;
    for (gmr_handle_t h = 1; h <= v.capacity; h++) {
        gmr_descriptor_t d;
        if (gmr_describe(b.reg, GMR_TRANSPORT, h, &d) == GMR_OK) out.push_back(h);
    }
    return out;
}

static void walk(const comm_mapping_t *m) {
    Bench b(m);
    const gmr_handle_t temp = b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT, "Temperature", "C");
    b.add("dir.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);                      // not readable by the transport
    const gmr_handle_t count = b.add("dir.count", GMR_I32, GMR_TRANSPORT, GMR_LOCAL);
    for (int i = 0; i < 12; i++) { char n[24]; std::snprintf(n, sizeof n, "dir.bulk%02d", i); b.add(n, GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL); }
    b.put(temp, 21.5, 10);
    const uint64_t rev = b.revision();
    const std::vector<gmr_handle_t> expected = readable(b);
    // initial request: after 0 with revision 0, then continue with the revision and the last handle
    std::vector<gmr_handle_t> seen;
    unsigned long after = 0;
    uint64_t at_rev = 0;
    for (int guard = 0; guard < 64; guard++) {
        const std::string reply = b.page(20, "w" + std::to_string(guard), after, at_rev);
        Row r;
        CHECK(parse_row(reply, &r));
        CHECK(b.topic() == std::string(PFX) + "/_dir/rows" && !b.accepted);        // claimed, but no write was applied
        CHECK(r.id == "w" + std::to_string(guard) && r.rev == rev);
        at_rev = r.rev;
        if (r.handle == 0) { CHECK(r.more == 0 && r.type == 0 && r.access == 0 && r.nlen == 0); break; }   // the end: no row
        seen.push_back((gmr_handle_t)r.handle);
        after = r.handle;
        if (r.handle == temp) {
            CHECK(r.type == GMR_F64 && r.access == 3 && r.quality == GMR_VALID);        // readable + writable by the transport
            CHECK(r.nlen == 8 && r.dlen == 11 && r.ulen == 1);
        }
        if (r.handle == count) CHECK(r.type == GMR_I32 && r.access == 1 && r.quality == GMR_MISSING && r.dlen == 0 && r.ulen == 0);
        CHECK(r.more == (after < expected.back() ? 1u : 0u));
        if (!r.more) {
            CHECK(true);
            break;
        }
    }
    CHECK(seen == expected);                                                          // every readable entity once, in handle order
    for (gmr_handle_t h : seen) CHECK(h != 0);
    CHECK(b.a.diagnostics(21).mqtt_named_errors == 0);
    // past the last entity: a row-less end marker, never an error
    Row end;
    CHECK(parse_row(b.page(30, "z", expected.back(), rev), &end) && end.handle == 0 && end.more == 0 && end.rev == rev);
}

static void cursor_rules(const comm_mapping_t *m) {
    Bench b(m);
    b.add("dir.a", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    const uint64_t rev = b.revision();
    // a continuation needs the revision it continues; an initial request must start at 0
    CHECK(b.page(1, "c1", 3, 0) == "v1;c1;err;bad_request");
    CHECK(b.topic() == std::string(PFX) + "/_dir/rows");
    // a wrong or stale revision is "busy", never a mix of two directories
    CHECK(b.page(1, "c2", 0, rev + 1) == "v1;c2;err;busy");
    const gmr_handle_t late = b.add("dir.late", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    CHECK(late != 0);
    CHECK(b.page(2, "c3", 1, rev) == "v1;c3;err;busy");
    // a cursor beyond the registry is a bad request
    CHECK(b.page(2, "c4", 100000, b.revision()) == "v1;c4;err;bad_request");
    // grammar: digits only, no leading zeros, exact field count, bounded
    for (const char *body : {"v1;g1;01;0", "v1;g1;a;0", "v1;g1;0;x", "v1;g1;0", "v1;g1;0;0;0", "v1;g1;-1;0", "v1;g1;0;00", "v1;g1;;0",
                             "v1;g1;0;123456789012345678901", "v1;g1;123456;0", "v1;g1; 0;0", "v1;g1;0;0;0;0;0;0;0", "v1;g1;0;0;0;0;0;0;0;"}) {
        const std::string reply = b.req(3, "page", body);
        CHECK(reply == "v1;g1;err;bad_request");
    }
    // no usable id: no reply at all, still counted malformed
    CHECK(b.req(3, "page", "v1;;0;0") == "" && b.req(3, "page", "v2;g;0;0") == "" && b.req(3, "page", "") == "" && b.req(3, "page", "v1;a b;0;0") == "");
    CHECK(b.a.diagnostics(4).mqtt_named_malformed >= 4);
}

static void fields(const comm_mapping_t *m) {
    Bench b(m);
    const std::string longest(95, 'x');
    const gmr_handle_t h = b.add(longest.c_str(), GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, "Teplota \xC4\x8D\x75t", "\xC2\xB0" "C",
                                 true, 300, 2, GMR_WIRE_S32, GMR_WORDS_LOW_FIRST, 2, 1500);
    const gmr_handle_t hidden = b.add("dir.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);
    b.add("dir.after_hidden", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);   // a readable neighbour must never answer for the hidden slot
    const uint64_t rev = b.revision();
    struct Spec { const char *f; std::string expect; } specs[] = {{"n", longest}, {"d", "Teplota \xC4\x8D\x75t"}, {"u", "\xC2\xB0" "C"},
                                                                  {"m", "1;300;2;3;1;2;1500"}};
    for (const Spec &s : specs) {
        std::string whole;
        unsigned long offset = 0;
        for (int guard = 0; guard < 20; guard++) {
            const std::string reply = b.field(5, "f" + std::to_string(guard), rev, h, s.f, offset);
            CHECK(b.topic() == std::string(PFX) + "/_dir/text" && !b.accepted);
            // v1;<id>;<handle>;<field>;<offset>;<total>;<chunk>  (the chunk is last and may contain anything but NUL)
            const std::string head = "v1;f" + std::to_string(guard) + ";" + std::to_string(h) + ";" + s.f + ";" + std::to_string(offset) + ";" + std::to_string(s.expect.size()) + ";";
            CHECK(reply.compare(0, head.size(), head) == 0);
            const std::string chunk = reply.substr(head.size());
            CHECK(chunk.size() <= 24);
            whole += chunk;
            offset += (unsigned long)chunk.size();
            if (chunk.empty() || offset >= s.expect.size()) break;
        }
        CHECK(whole == s.expect);                                                    // exact bytes, no interpretation
    }
    // offset at the end is an empty chunk; beyond it is out of range
    CHECK(b.field(6, "e1", rev, h, "n", 95) == "v1;e1;" + std::to_string(h) + ";n;95;95;");
    CHECK(b.field(6, "e2", rev, h, "n", 96) == "v1;e2;err;range");
    CHECK(b.topic() == std::string(PFX) + "/_dir/text");
    // an entity that is not readable by the transport is unknown: nothing about it leaks
    CHECK(b.field(6, "e3", rev, hidden, "n", 0) == "v1;e3;err;unknown");
    CHECK(b.field(6, "e4", rev, 99, "n", 0) == "v1;e4;err;unknown");
    CHECK(b.field(6, "e5", rev, 0, "n", 0) == "v1;e5;err;bad_request");
    CHECK(b.field(6, "e6", rev, h, "x", 0) == "v1;e6;err;bad_request");
    CHECK(b.field(6, "e7", rev + 1, h, "n", 0) == "v1;e7;err;busy");
    // an entity that is not mapped reports zeros for the physical part
    const gmr_handle_t unmapped = b.add("dir.unmapped", GMR_U32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, "", "", false, 0, 0, GMR_WIRE_NATIVE, GMR_WORDS_HIGH_FIRST, 0, 250);
    CHECK(b.field(6, "m1", b.revision(), unmapped, "m", 0) == "v1;m1;" + std::to_string(unmapped) + ";m;0;15;0;0;0;0;0;0;250");
    // a field of an entity without display name or unit is empty
    const gmr_handle_t plain = b.add("dir.plain", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    CHECK(b.field(7, "e8", b.revision(), plain, "d", 0) == "v1;e8;" + std::to_string(plain) + ";d;0;0;");
    CHECK(b.field(7, "e9", b.revision(), plain, "u", 0) == "v1;e9;" + std::to_string(plain) + ";u;0;0;");
}

static void bounds(const comm_mapping_t *m) {
    Bench b(m);
    const gmr_handle_t h = b.add("dir.a", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, "A", "x");
    // the longest id (12), the largest handle and a very large revision still fit the 64 byte reply
    const std::string id = "abcdefghijkl";
    const std::string reply = b.req(1, "page", "v1;" + id + ";0;0");
    CHECK(!reply.empty() && reply.size() < COMM_MQTT_REPLY_PAYLOAD_MAX);
    const std::string too_long = "abcdefghijklm";
    CHECK(b.req(1, "page", "v1;" + too_long + ";0;0") == "");                        // an id over 12 is not usable
    const std::string f = b.field(1, id, b.revision(), h, "n", 0);
    CHECK(!f.empty() && f.size() < COMM_MQTT_REPLY_PAYLOAD_MAX);
}

static void gating(const comm_mapping_t *m) {
    {   // off without a prefix: nothing is claimed and nothing is answered
        Bench b(m, "");
        CHECK(b.req(1, "page", "v1;g;0;0") == "" && !b.accepted);
        CHECK(b.a.diagnostics(1).mqtt_named_requests == 0);
    }
    {   // retained requests are never executed; a request outside a live connection is not input
        Bench b(m);
        CHECK(b.req(1, "page", "v1;g;0;0", true) == "" && !b.accepted);
        CHECK(b.a.diagnostics(1).mqtt_named_retained == 1);
        Bench off(m, PFX, false);
        CHECK(off.req(1, "page", "v1;g;0;0") == "" && !off.accepted);
    }
    {   // no heartbeat is needed: the directory is structural, never a value
        Bench b(m);
        CHECK(b.req(1, "page", "v1;g;0;0").compare(0, 5, "v1;g;") == 0);
    }
    {   // other leaves below _dir are not ours, and `_dir` is not special for entities named like it
        Bench b(m);
        const std::string tp = std::string(PFX) + "/_dir/set";
        const uint8_t body[] = "v1;1;5";
        b.accepted = b.a.on_mqtt_message(1, tp.c_str(), body, sizeof body - 1, false);
        comm_mqtt_reply_t r;
        b.a.take_mqtt_reply(&r);
        CHECK(std::string(r.payload) == "v1;1;err;unknown");                         // an (absent) entity called "_dir"
        CHECK(b.req(2, "rows", "v1;g;0;0") == "" && b.req(2, "text", "v1;g;0;0") == "" && b.req(2, "pages", "v1;g;0;0") == "");
    }
}

// The same registry seen over RTU and over MQTT must agree on type, access, quality and string lengths.
static void rtu_parity(const comm_mapping_t *m) {
    gmr_t *reg = fx_registry(m);
    const gmr_handle_t h1 = [&] {
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "dir.temp"); std::snprintf(d.display_name, sizeof d.display_name, "Temperature");
        std::snprintf(d.unit, sizeof d.unit, "C"); std::snprintf(d.group, sizeof d.group, "dir"); std::snprintf(d.owner, sizeof d.owner, "test");
        d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_LOCAL | GMR_TRANSPORT; d.max_age_ms = 1500;
        d.modbus_mapped = true; d.modbus_address = 300; d.modbus_words = 2; d.wire_type = GMR_WIRE_S32; d.word_order = GMR_WORDS_LOW_FIRST; d.decimals = 2;
        gmr_handle_t h = 0;
        CHECK(gmr_register(reg, &d, &h) == GMR_OK);
        gmr_sample_t s{}; s.type = GMR_F64; s.quality = GMR_VALID; s.value.f64 = 1.0; s.received_ms = 5;
        CHECK(gmr_write(reg, GMR_LOCAL, h, &s) == GMR_OK);
        return h;
    }();
    CommunicationAdapter rtu, mqtt;
    CHECK(rtu.set_rtu_directory_base(1000) == COMM_OK && mqtt.set_named_mqtt_prefix(PFX) == COMM_OK);
    comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg}, mc = {COMM_TRANSPORT_MQTT, m, 10000, reg};
    CHECK(rtu.start(rc, 0) == COMM_OK && mqtt.start(mc, 0) == COMM_OK);
    mqtt.on_mqtt_connection(0, true);
    gmr_versions_t v{};
    CHECK(gmr_versions(reg, &v) == GMR_OK);
    const uint32_t meta = 1000 + 16 + (uint32_t)v.capacity + 16 * (h1 - 1), qual = 1000 + 16 + (h1 - 1);
    auto words = [&](uint32_t address, uint16_t count, uint16_t *out) {
        uint8_t f[16], r[300];
        size_t n = 0;
        f[n++] = 17; f[n++] = 3; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = 0; f[n++] = (uint8_t)count;
        uint16_t c = 0xFFFF;
        for (size_t i = 0; i < n; i++) { c ^= f[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
        f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8);
        const size_t out_n = rtu.on_rtu_frame(10, f, n, r, sizeof r);
        CHECK(out_n == (size_t)(5 + 2 * count));
        for (int i = 0; i < count && out_n == (size_t)(5 + 2 * count); i++) out[i] = (uint16_t)((r[3 + 2 * i] << 8) | r[4 + 2 * i]);
    };
    uint16_t md[16] = {}, q[1] = {};
    words(meta, 16, md);
    words(qual, 1, q);
    const std::string tp = std::string(PFX) + "/_dir/page";
    const std::string body = "v1;p;" + std::to_string(h1 - 1) + ";" + (h1 == 1 ? "0" : std::to_string((unsigned long long)v.revision));
    mqtt.on_mqtt_message(10, tp.c_str(), (const uint8_t *)body.data(), body.size(), false);
    comm_mqtt_reply_t rep;
    CHECK(mqtt.take_mqtt_reply(&rep));
    Row r;
    CHECK(parse_row(std::string(rep.payload, rep.length), &r));
    CHECK(r.handle == h1 && r.type == md[1] && r.access == (md[5] & 3u) && r.quality == q[0]);
    CHECK(r.nlen == md[12] && r.dlen == md[13] && r.ulen == md[14] && r.rev == v.revision);
    {   // the numeric metadata field carries what RTU words 2..7 carry
        const std::string ft = std::string(PFX) + "/_dir/field";
        const std::string fb = "v1;q;" + std::to_string((unsigned long long)v.revision) + ";" + std::to_string(h1) + ";m;0";
        mqtt.on_mqtt_message(11, ft.c_str(), (const uint8_t *)fb.data(), fb.size(), false);
        CHECK(mqtt.take_mqtt_reply(&rep));
        const std::vector<std::string> f = split(std::string(rep.payload, rep.length));
        CHECK(f.size() == 13 && f[3] == "m");   // v1;id;handle;m;offset;total; then the seven numbers
        const std::string chunk = std::string(rep.payload, rep.length).substr(std::string("v1;q;" + std::to_string(h1) + ";m;0;18;").size());
        const std::vector<std::string> m7 = split(chunk);
        CHECK(m7.size() == 7);
        if (m7.size() == 7) {
            CHECK(std::stoul(m7[0]) == ((md[5] >> 2) & 1u) && std::stoul(m7[1]) == md[3] && std::stoul(m7[2]) == md[4]);
            CHECK(std::stoul(m7[3]) == (md[2] >> 12) && std::stoul(m7[4]) == ((md[2] >> 8) & 0xFu) && std::stoul(m7[5]) == (md[2] & 0xFFu));
            CHECK(std::stoul(m7[6]) == (((unsigned long)md[6] << 16) | md[7]));
        }
    }
    CHECK(rtu.stop(20) && mqtt.stop(20));
}

int run_mqtt_directory_cases(const comm_mapping_t *m) {
    bad = 0;
    walk(m);
    cursor_rules(m);
    fields(m);
    bounds(m);
    gating(m);
    rtu_parity(m);
    return bad;
}
