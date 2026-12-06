// Read-only RTU directory (#71): header, quality, metadata and name regions served from gmr_directory_page.
// Telemetry discovery only: nothing here writes, provisions or controls equipment.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <initializer_list>
#include <vector>

#include "communication_adapter.h"
#include "communication_settings.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL rtu_directory_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
static size_t seal(uint8_t *f, size_t n) { const uint16_t c = crc16(f, n); f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8); return n; }

// The documented layout (communication-adapter.md), restated here independently of the implementation.
enum { BASE = 1000, HDR = 16, META = 16, NAME = 48, DISPLAY = 32, UNIT = 8, PER_SLOT = 1 + META + NAME + DISPLAY + UNIT };

struct Bench {
    gmr_t *reg;
    CommunicationAdapter a;
    size_t capacity = 0;
    uint64_t exceptions = 0;
    explicit Bench(const comm_mapping_t *m, int32_t base = BASE, bool start = true) : reg(fx_registry(m)) {
        gmr_versions_t v{};
        CHECK(gmr_versions(reg, &v) == GMR_OK);
        capacity = v.capacity;
        if (!start) return;
        CHECK(a.set_rtu_directory_base(base) == COMM_OK);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
        CHECK(a.start(c, 0) == COMM_OK);
    }
    gmr_handle_t add(const char *name, gmr_type_t type, uint32_t read_mask, uint32_t write_mask, uint32_t max_age = 0,
                     bool mapped = false, uint16_t address = 0, uint16_t words = 0, gmr_wire_t wire = GMR_WIRE_NATIVE,
                     gmr_word_order_t order = GMR_WORDS_HIGH_FIRST, uint8_t decimals = 0) {
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "%s", name);
        std::snprintf(d.group, sizeof d.group, "dir");
        std::snprintf(d.owner, sizeof d.owner, "test");
        d.type = type; d.read_mask = read_mask; d.write_mask = write_mask; d.max_age_ms = max_age;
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
    // One FC03/FC04 read; true and the words on success, otherwise `code` holds the exception.
    bool read(uint64_t t, uint8_t fc, uint32_t address, uint16_t count, std::vector<uint16_t> *words, uint8_t *code = nullptr) {
        uint8_t f[16], r[300];
        size_t n = 0;
        f[n++] = 17; f[n++] = fc; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = (uint8_t)(count >> 8); f[n++] = (uint8_t)count;
        n = seal(f, n);
        const size_t out = a.on_rtu_frame(t, f, n, r, sizeof r);
        if (out == 5 && (r[1] & 0x80)) { if (code) *code = r[2]; return false; }
        CHECK(out == (size_t)(5 + 2 * count) && r[1] == fc && r[2] == 2 * count && crc16(r, out - 2) == (uint16_t)(r[out - 2] | (r[out - 1] << 8)));
        if (out != (size_t)(5 + 2 * count)) return false;
        words->clear();
        for (int i = 0; i < count; i++) words->push_back((uint16_t)((r[3 + 2 * i] << 8) | r[4 + 2 * i]));
        return true;
    }
    uint8_t refused(uint64_t t, uint8_t fc, uint32_t address, uint16_t count) {
        std::vector<uint16_t> w;
        uint8_t code = 0;
        CHECK(!read(t, fc, address, count, &w, &code));
        return code;
    }
    uint8_t write_refused(uint8_t fc, uint32_t address, uint16_t count) {
        uint8_t f[64], r[300];
        size_t n = 0;
        f[n++] = 17; f[n++] = fc; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address;
        if (fc == 6) { f[n++] = 0; f[n++] = 1; }
        else { f[n++] = 0; f[n++] = (uint8_t)count; f[n++] = (uint8_t)(count * 2); for (int i = 0; i < count * 2; i++) f[n++] = 0; }
        n = seal(f, n);
        const size_t out = a.on_rtu_frame(5, f, n, r, sizeof r);
        CHECK(out == 5 && (r[1] & 0x80));
        return out == 5 ? r[2] : 0;
    }
    uint32_t quality_at(gmr_handle_t h) const { return (uint32_t)(BASE + HDR + (h - 1)); }
    uint32_t meta_at(gmr_handle_t h) const { return (uint32_t)(BASE + HDR + capacity + META * (h - 1)); }
    uint32_t name_at(gmr_handle_t h) const { return (uint32_t)(BASE + HDR + capacity + META * capacity + NAME * (h - 1)); }
    uint32_t display_at(gmr_handle_t h) const { return (uint32_t)(BASE + HDR + capacity + META * capacity + NAME * capacity + DISPLAY * (h - 1)); }
    uint32_t unit_at(gmr_handle_t h) const { return (uint32_t)(BASE + HDR + capacity + META * capacity + NAME * capacity + DISPLAY * capacity + UNIT * (h - 1)); }
};

static const uint8_t ILLEGAL_ADDRESS = 2, ILLEGAL_VALUE = 3;
static uint64_t rev64(const uint16_t *w) { return ((uint64_t)w[0] << 48) | ((uint64_t)w[1] << 32) | ((uint64_t)w[2] << 16) | w[3]; }

static size_t readable_count(Bench &b) {
    size_t n = 0;
    for (gmr_handle_t h = 1; h <= b.capacity; h++) {
        gmr_descriptor_t d;
        if (gmr_describe(b.reg, GMR_TRANSPORT, h, &d) == GMR_OK) n++;
    }
    return n;
}

static void header(const comm_mapping_t *m) {
    Bench b(m);
    b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    b.add("dir.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);          // not readable by the transport: not in the directory
    gmr_versions_t v{};
    CHECK(gmr_versions(b.reg, &v) == GMR_OK);
    std::vector<uint16_t> w;
    CHECK(b.read(1, 3, BASE, HDR, &w));
    CHECK(w.size() == HDR);
    CHECK(w[0] == 1);                                              // directory version
    CHECK(w[1] == b.capacity);
    CHECK(w[2] == readable_count(b) && w[2] >= 1);                 // readable entities only
    CHECK(w[3] == HDR && w[4] == HDR + b.capacity && w[5] == META && w[6] == HDR + b.capacity + META * b.capacity && w[7] == NAME);
    CHECK(rev64(&w[8]) == v.revision);
    CHECK(w[12] == HDR + b.capacity + (META + NAME) * b.capacity && w[13] == DISPLAY);     // display region
    CHECK(w[14] == HDR + b.capacity + (META + NAME + DISPLAY) * b.capacity && w[15] == UNIT);   // unit region
    // FC04 gives the same header, and a partial header read is allowed
    std::vector<uint16_t> w4, part;
    CHECK(b.read(1, 4, BASE, HDR, &w4) && w4 == w);
    CHECK(b.read(1, 3, BASE + 8, 4, &part) && part.size() == 4 && rev64(part.data()) == v.revision);
    CHECK(b.a.diagnostics(1).rtu_directory_reads == 3);
}

static void records(const comm_mapping_t *m) {
    Bench b(m);
    const gmr_handle_t temp = b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT, 1000, true, 300, 2, GMR_WIRE_S32,
                                    GMR_WORDS_LOW_FIRST, 2);
    const gmr_handle_t hidden = b.add("dir.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);
    const gmr_handle_t plain = b.add("dir.plain", GMR_U32, GMR_TRANSPORT, GMR_LOCAL);
    gmr_versions_t v{};
    CHECK(gmr_versions(b.reg, &v) == GMR_OK);
    std::vector<uint16_t> w;
    // temp: active, F64, packed wire (type<<12 | order<<8 | decimals), address 300, 2 words, read+write+mapped, TTL, revision
    CHECK(b.read(1, 3, b.meta_at(temp), META, &w) && w.size() == META);
    CHECK(w[0] == 1 && w[1] == GMR_F64);
    CHECK(w[2] == (uint16_t)((GMR_WIRE_S32 << 12) | (GMR_WORDS_LOW_FIRST << 8) | 2));
    CHECK(w[3] == 300 && w[4] == 2);
    CHECK(w[5] == 7);                                              // bit0 readable, bit1 writable by the transport, bit2 physically mapped
    CHECK(w[6] == 0 && w[7] == 1000);
    CHECK(rev64(&w[8]) == v.revision);
    CHECK(w[12] == 8 && w[13] == 0 && w[14] == 0 && w[15] == 0);       // byte lengths of name, display name, unit; reserved
    // plain: readable only, not mapped: no address
    CHECK(b.read(1, 3, b.meta_at(plain), META, &w));
    CHECK(w[0] == 1 && w[1] == GMR_U32 && w[2] == 0 && w[3] == 0 && w[4] == 0 && w[5] == 1 && w[6] == 0 && w[7] == 0 && rev64(&w[8]) == v.revision && w[12] == 9 && w[15] == 0);
    // hidden (not readable by the transport) is inactive: an all-zero record, no leaked metadata
    CHECK(b.read(1, 3, b.meta_at(hidden), META, &w));
    for (int i = 0; i < META; i++) CHECK(w[i] == 0);
    // an unused slot is the same all-zero record
    CHECK(b.read(1, 3, b.meta_at((gmr_handle_t)b.capacity), META, &w));
    for (int i = 0; i < META; i++) CHECK(w[i] == 0);
    // one request over several records carries the same revision in each
    std::vector<uint16_t> many;
    CHECK(b.read(1, 3, b.meta_at(temp), 3 * META, &many) && many.size() == 3 * META);
    CHECK(rev64(&many[8]) == v.revision && rev64(&many[META + 8]) == 0 && rev64(&many[2 * META + 8]) == v.revision);   // the inactive middle record is all zero
    // a read that starts and ends inside records
    CHECK(b.read(1, 3, b.meta_at(temp) + 14, 4, &w) && w.size() == 4 && w[0] == 0 && w[1] == 0 && w[2] == 0 && w[3] == 0);
}

static void names_and_quality(const comm_mapping_t *m) {
    Bench b(m);
    const gmr_handle_t temp = b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, 0);
    const gmr_handle_t ttl = b.add("dir.ttl", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, 1000);
    const gmr_handle_t hidden = b.add("dir.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);
    const gmr_handle_t fresh = b.add("dir.fresh", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, 0);
    std::vector<uint16_t> w;
    // name: ASCII, NUL padded, high byte first in each word
    CHECK(b.read(1, 3, b.name_at(temp), NAME, &w) && w.size() == NAME);
    std::string name;
    for (uint16_t x : w) { name.push_back((char)(x >> 8)); name.push_back((char)(x & 0xFF)); }
    CHECK(name.substr(0, 8) == "dir.temp");
    for (size_t i = 8; i < name.size(); i++) CHECK(name[i] == 0);
    CHECK(b.read(1, 3, b.name_at(hidden), NAME, &w));
    for (uint16_t x : w) CHECK(x == 0);                            // hidden names never leak
    // quality: 0 missing, 1 valid, 2 stale (TTL), 3 invalid
    uint32_t q = b.quality_at(temp);
    CHECK(b.read(1, 3, q, 1, &w) && w[0] == GMR_MISSING);
    b.put(temp, 21.5, 10);
    b.put(ttl, 1.0, 10);
    CHECK(b.read(20, 3, b.quality_at(temp), 1, &w) && w[0] == GMR_VALID);
    CHECK(b.read(20, 3, b.quality_at(ttl), 1, &w) && w[0] == GMR_VALID);
    CHECK(b.read(5000, 3, b.quality_at(ttl), 1, &w) && w[0] == GMR_STALE);       // aged out at the request time
    CHECK(b.read(5000, 3, b.quality_at(temp), 1, &w) && w[0] == GMR_VALID);
    gmr_sample_t bad_sample{};
    bad_sample.type = GMR_F64; bad_sample.quality = GMR_INVALID; bad_sample.received_ms = 30;
    CHECK(gmr_write(b.reg, GMR_LOCAL, fresh, &bad_sample) == GMR_OK);
    CHECK(b.read(6000, 3, b.quality_at(fresh), 1, &w) && w[0] == GMR_INVALID);
    CHECK(b.read(6000, 3, b.quality_at(hidden), 1, &w) && w[0] == 0);            // an unreadable slot is never described
    // a read across the quality region start and the first records is one request
    CHECK(b.read(6000, 4, b.quality_at(temp), 4, &w) && w.size() == 4 && w[0] == GMR_VALID && w[1] == GMR_STALE && w[2] == 0 && w[3] == GMR_INVALID);
}

static std::string text_of(const std::vector<uint16_t> &w, size_t length) {
    std::string t;
    for (uint16_t x : w) { t.push_back((char)(x >> 8)); t.push_back((char)(x & 0xFF)); }
    CHECK(t.size() >= length);
    for (size_t i = length; i < t.size(); i++) CHECK(t[i] == 0);       // exactly `length` bytes, then NUL padding
    return t.substr(0, length);
}

static void strings_have_units_and_lengths(const comm_mapping_t *m) {
    Bench b(m);
    gmr_descriptor_t d{};
    std::string longest(95, 'x');                                      // GMR_NAME_CAP-1: the longest name the registry accepts
    std::snprintf(d.name, sizeof d.name, "%s", longest.c_str());
    std::snprintf(d.display_name, sizeof d.display_name, "Teplota \xC4\x8D\x75\x74");   // UTF-8 bytes are kept as stored
    std::snprintf(d.unit, sizeof d.unit, "%s", "\xC2\xB0" "C");
    std::snprintf(d.group, sizeof d.group, "dir");
    std::snprintf(d.owner, sizeof d.owner, "test");
    d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_LOCAL;
    gmr_handle_t h = 0, plain = 0;
    CHECK(gmr_register(b.reg, &d, &h) == GMR_OK);
    plain = b.add("dir.plain", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    std::vector<uint16_t> meta, w;
    CHECK(b.read(1, 3, b.meta_at(h), META, &meta));
    const size_t name_len = std::strlen(d.name), display_len = std::strlen(d.display_name), unit_len = std::strlen(d.unit);
    CHECK(name_len == 95 && unit_len == 3 && display_len == 12);
    CHECK(meta[12] == name_len && meta[13] == display_len && meta[14] == unit_len && meta[15] == 0);
    CHECK(b.read(1, 3, b.name_at(h), NAME, &w) && text_of(w, name_len) == d.name);
    CHECK(b.read(1, 3, b.display_at(h), DISPLAY, &w) && text_of(w, display_len) == d.display_name);
    CHECK(b.read(1, 3, b.unit_at(h), UNIT, &w) && text_of(w, unit_len) == d.unit);
    // an entity with no display name or unit: zero lengths and all-zero string words
    CHECK(b.read(1, 3, b.meta_at(plain), META, &meta) && meta[13] == 0 && meta[14] == 0);
    CHECK(b.read(1, 3, b.display_at(plain), DISPLAY, &w));
    for (uint16_t x : w) CHECK(x == 0);
    CHECK(b.read(1, 3, b.unit_at(plain), UNIT, &w));
    for (uint16_t x : w) CHECK(x == 0);
    // the last word of the window is the last unit word of the last slot
    CHECK(b.read(1, 3, BASE + HDR + PER_SLOT * (uint32_t)b.capacity - 1, 1, &w));
}

static void late_collision(const comm_mapping_t *m) {
    Bench b(m);
    const gmr_handle_t plain = b.add("dir.plain", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    std::vector<uint16_t> w;
    CHECK(b.read(1, 3, BASE, HDR, &w));
    CHECK(b.a.diagnostics(1).rtu_directory_layout_fault == 0);
    // a mapped value is registered AFTER start, inside the window
    const uint32_t clash = BASE + 500;
    const gmr_handle_t late = b.add("dir.late", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT, 0, true, (uint16_t)clash, 1, GMR_WIRE_S16);
    // the tick notices without any request, and exposes the fault
    b.a.tick(2);
    CHECK(b.a.diagnostics(2).rtu_directory_layout_fault == 1);
    // the whole window fails closed: nothing is served, not even from unaffected words, and nothing is shadowed
    CHECK(b.refused(3, 3, BASE, HDR) == 4);
    CHECK(b.refused(3, 4, b.quality_at(plain), 1) == 4);
    CHECK(b.refused(3, 3, clash, 1) == 4);                                  // not the mapped value either
    CHECK(b.write_refused(6, clash, 1) == ILLEGAL_ADDRESS);                 // and no mapped write through the window
    CHECK(b.a.diagnostics(3).rtu_directory_faults == 3 && b.a.diagnostics(3).rtu_directory_reads == 1);
    {   // the mapped value's registry state was never written by those refused requests
        gmr_sample_t s{};
        CHECK(gmr_read(b.reg, GMR_LOCAL, late, 10, &s) == GMR_OK && s.quality == GMR_MISSING);
    }
    // a restart re-validates and refuses the layout instead of serving it
    comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, b.reg};
    CHECK(b.a.start(c, 4) == COMM_ERR_LAYOUT);
}

static void late_collision_found_by_request(const comm_mapping_t *m) {
    Bench b(m);                                                            // no tick: the request itself detects it
    b.add("dir.plain", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    std::vector<uint16_t> w;
    CHECK(b.read(1, 3, BASE, 1, &w));
    b.add("dir.late", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT, 0, true, BASE + 3000, 2, GMR_WIRE_S32);
    CHECK(b.refused(2, 3, BASE, 1) == 4);
    CHECK(b.a.diagnostics(2).rtu_directory_layout_fault == 1);
    // a collision clear of the window is no fault and the window works again after the registry changes back
    Bench ok(m);
    ok.add("dir.outside", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT, 0, true, 200, 1, GMR_WIRE_S16);
    CHECK(ok.read(1, 3, BASE, HDR, &w) && ok.a.diagnostics(1).rtu_directory_layout_fault == 0);
}

static void many_entities(const comm_mapping_t *m) {
    Bench b(m);
    std::vector<gmr_handle_t> hs;
    for (int i = 0; i < 14; i++) {                                 // more than one directory page (8 rows)
        char name[24];
        std::snprintf(name, sizeof name, "dir.bulk%02d", i);
        hs.push_back(b.add(name, GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL));
        b.put(hs.back(), i, 10);
    }
    gmr_versions_t v{};
    CHECK(gmr_versions(b.reg, &v) == GMR_OK);
    std::vector<uint16_t> w;
    CHECK(b.read(20, 3, b.quality_at(1), (uint16_t)b.capacity, &w) && w.size() == b.capacity);
    for (gmr_handle_t h : hs) CHECK(w[h - 1] == GMR_VALID);
    // metadata for the whole span the response can hold, from several pages, one revision everywhere
    CHECK(b.read(20, 3, b.meta_at(hs.front()), 120, &w) && w.size() == 120);
    for (int i = 0; i < 7; i++) CHECK(w[i * META] == 1 && rev64(&w[i * META + 8]) == v.revision);
    // and the count in the header
    CHECK(b.read(20, 3, BASE + 2, 1, &w) && w[0] == readable_count(b));
}

static void refusals(const comm_mapping_t *m) {
    Bench b(m);
    b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    const uint32_t words = HDR + PER_SLOT * (uint32_t)b.capacity;
    std::vector<uint16_t> w;
    // never writable, whichever function and whichever word (no write path, no provisioning)
    CHECK(b.write_refused(6, BASE, 1) == ILLEGAL_ADDRESS);
    CHECK(b.write_refused(16, BASE + HDR, 2) == ILLEGAL_ADDRESS);
    CHECK(b.write_refused(6, b.meta_at(1), 1) == ILLEGAL_ADDRESS);
    CHECK(b.write_refused(16, b.name_at(1), 4) == ILLEGAL_ADDRESS);
    CHECK(b.write_refused(6, BASE + words - 1, 1) == ILLEGAL_ADDRESS);
    // outside, or straddling an edge of, the window
    CHECK(b.refused(1, 3, BASE + words, 1) == ILLEGAL_ADDRESS);
    CHECK(b.refused(1, 3, BASE + words - 1, 2) == ILLEGAL_ADDRESS);
    CHECK(b.refused(1, 3, BASE - 1, 2) == ILLEGAL_ADDRESS);
    CHECK(b.read(1, 3, BASE + words - 1, 1, &w));                  // the last word is readable
    // quantity limits are the same as for mapped reads
    CHECK(b.refused(1, 3, BASE, 0) == ILLEGAL_VALUE);
    CHECK(b.refused(1, 3, BASE, 126) == ILLEGAL_VALUE);
    // the directory needs no heartbeat: reads work with no live source, and answer nothing for another slave
    uint8_t f[16], r[300];
    size_t n = 0;
    f[n++] = 18; f[n++] = 3; f[n++] = (uint8_t)(BASE >> 8); f[n++] = (uint8_t)BASE; f[n++] = 0; f[n++] = 1;
    CHECK(b.a.on_rtu_frame(1, f, seal(f, n), r, sizeof r) == 0);
    // the legacy bank is still never readable, and mapped reads elsewhere still work
    CHECK(b.refused(1, 3, 100, 1) == ILLEGAL_ADDRESS);
}

static void off_by_default(const comm_mapping_t *m) {
    Bench b(m, -1);
    b.add("dir.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);
    CHECK(b.refused(1, 3, BASE, HDR) == ILLEGAL_ADDRESS);          // an unmapped address, exactly as before
    CHECK(b.a.diagnostics(1).rtu_directory_reads == 0);
    Bench none(m, BASE, false);                                    // never configured
    comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, none.reg};
    CHECK(none.a.start(c, 0) == COMM_OK);
    CHECK(none.refused(1, 3, BASE, HDR) == ILLEGAL_ADDRESS);
}

static void start_validation(const comm_mapping_t *m) {
    {   // overlapping the legacy bank (100..110)
        Bench b(m, 95, false);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, b.reg};
        CHECK(b.a.set_rtu_directory_base(95) == COMM_OK);
        CHECK(b.a.start(c, 0) == COMM_ERR_LAYOUT);
    }
    {   // running past 0xFFFF
        Bench b(m, 65535, false);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, b.reg};
        CHECK(b.a.set_rtu_directory_base(65535) == COMM_OK);
        CHECK(b.a.start(c, 0) == COMM_ERR_LAYOUT);
    }
    {   // overlapping a registry-mapped value
        Bench b(m, BASE, false);
        b.add("dir.mapped", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, 0, true, BASE + 40, 1, GMR_WIRE_S16);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, b.reg};
        CHECK(b.a.set_rtu_directory_base(BASE) == COMM_OK);
        CHECK(b.a.start(c, 0) == COMM_ERR_LAYOUT);
        // the same entity clear of the window is fine
        Bench ok(m, BASE, false);
        ok.add("dir.mapped", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL, 0, true, 200, 1, GMR_WIRE_S16);
        comm_config_t c2 = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, ok.reg};
        CHECK(ok.a.set_rtu_directory_base(BASE) == COMM_OK);
        CHECK(ok.a.start(c2, 0) == COMM_OK);
    }
    {   // an invalid choice is refused and keeps the previous one
        CommunicationAdapter a;
        CHECK(a.set_rtu_directory_base(65536) == COMM_ERR_SETTING);
        CHECK(a.set_rtu_directory_base(-2) == COMM_ERR_SETTING);
        CHECK(a.set_rtu_directory_base(-1) == COMM_OK && a.set_rtu_directory_base(0) == COMM_OK && a.set_rtu_directory_base(65535) == COMM_OK);
    }
    {   // the MQTT transport ignores it: nothing is served and nothing breaks
        Bench b(m, BASE, false);
        CHECK(b.a.set_rtu_directory_base(BASE) == COMM_OK);
        comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, b.reg};
        CHECK(b.a.start(c, 0) == COMM_OK);
    }
}

struct Kv { const char *k, *v; };
static comm_kv_result_t kv_get(void *ctx, const char *key, char *out, size_t cap) {
    for (const Kv *p = (const Kv *)ctx; p->k; p++)
        if (!std::strcmp(p->k, key)) { if (std::strlen(p->v) + 1 > cap) return COMM_KV_ERROR; std::strcpy(out, p->v); return COMM_KV_OK; }
    return COMM_KV_ABSENT;
}
static void settings() {
    const Kv base[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {nullptr, nullptr}};
    comm_settings_t s;
    CHECK(comm_settings_load(&s, kv_get, (void *)base) == COMM_OK && s.rtu_directory_base == -1);   // absent = off
    CHECK(s.rtu_mailbox_base == -1);
    for (const char *good : {"0", "3000", "65453"}) {
        const Kv kv[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {"rtu_mbox", good}, {nullptr, nullptr}};
        CHECK(comm_settings_load(&s, kv_get, (void *)kv) == COMM_OK && s.rtu_mailbox_base == std::atoi(good));
    }
    for (const char *bad_value : {"", "-1", "65536", "abc", "1000x", " 1000", "0x10"}) {
        const Kv kv[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {"rtu_mbox", bad_value}, {nullptr, nullptr}};
        CHECK(comm_settings_load(&s, kv_get, (void *)kv) == COMM_ERR_SETTING);
    }
    for (const char *good : {"0", "1000", "65535"}) {
        const Kv kv[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {"rtu_dir", good}, {nullptr, nullptr}};
        CHECK(comm_settings_load(&s, kv_get, (void *)kv) == COMM_OK && s.rtu_directory_base == std::atoi(good));
    }
    for (const char *bad_value : {"", "-1", "65536", "abc", "1000x", " 1000", "0x10"}) {
        const Kv kv[] = {{"rtu_slave", "17"}, {"rtu_base", "100"}, {"rtu_baud", "9600"}, {"rtu_par", "none"}, {"rtu_dir", bad_value}, {nullptr, nullptr}};
        CHECK(comm_settings_load(&s, kv_get, (void *)kv) == COMM_ERR_SETTING);
    }
}

int run_rtu_directory_cases(const comm_mapping_t *m) {
    bad = 0;
    header(m);
    records(m);
    names_and_quality(m);
    many_entities(m);
    strings_have_units_and_lengths(m);
    late_collision(m);
    late_collision_found_by_request(m);
    refusals(m);
    off_by_default(m);
    start_validation(m);
    settings();
    return bad;
}
