// Staged manifest delivery through the RTU management mailbox (#22, #71 PR B). The shared fixture
// shared/fixtures/communication/v1/manifest_delivery.json is run through CommunicationAdapter::on_rtu_frame with an
// INJECTED authority: the same ManifestWire frames the MQTT ingress carries travel as ASCII bytes inside ONE FC16 write
// of the request registers, and the reply is read back with FC03. Default deny: no authority = no mailbox. Synthetic
// addresses only; nothing here assigns a production register or controls equipment.
//
// Layout restated here independently of the implementation (base = configured mailbox base):
//   +0 opcode 1 BEGIN 2 CHUNK 3 COMMIT 4 ABORT   +1..48 request bytes (96 max, high byte first)   +49 request length 1..96
//   +50 reply length (0 = no reply)              +51..82 reply bytes (64 max, high byte first)
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "communication_adapter.h"
#include "communication_adapter_c.h"
#include "communication_manifest_handoff.h"
#include "communication_manifest_stage.h"   // private: only the CRC helper, to build begin frames
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL rtu_mailbox_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)
#define CHECK_EQ(a, b) do { const std::string va_ = (a), vb_ = (b); if (va_ != vb_) { std::fprintf(stderr, "FAIL rtu_mailbox_cases.cpp:%d: '%s' != '%s'\n", __LINE__, va_.c_str(), vb_.c_str()); bad++; } } while (0)

using namespace smarthome;

namespace {
enum { BASE = 3000, REQ_WORDS = 50, REPLY_AT = 50, REPLY_WORDS = 33, SPAN = 83, SLAVE = 17 };
enum { OP_BEGIN = 1, OP_CHUNK = 2, OP_COMMIT = 3, OP_ABORT = 4 };
enum { EX_FUNCTION = 1, EX_ADDRESS = 2, EX_VALUE = 3, EX_FAILURE = 4 };

uint16_t crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1); }
    return c;
}
size_t seal(uint8_t *f, size_t n) { const uint16_t c = crc16(f, n); f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8); return n; }

struct Authority {
    uint32_t principal = 0;          // 0: the ingress is not authenticated
    uint32_t denied = 0;             // this principal is refused by authorize
    int principal_calls = 0;
    comm_transport_t last_transport = COMM_TRANSPORT_MQTT;
};
uint32_t principal_of(void *c, comm_transport_t t) { Authority *a = static_cast<Authority *>(c); a->principal_calls++; a->last_transport = t; return a->principal; }
bool authorize(void *c, ManifestOp, uint32_t principal) { return static_cast<Authority *>(c)->denied != principal; }

int opcode_of(const std::string &step) {
    if (step == "begin") return OP_BEGIN;
    if (step == "chunk") return OP_CHUNK;
    if (step == "commit") return OP_COMMIT;
    if (step == "abort") return OP_ABORT;
    return 0;
}

std::string begin_for(const MwSession &s, unsigned session, unsigned revision) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "v1;%u;%u;%zu;%08x", session, revision, s.body_len,
                  static_cast<unsigned>(manifest_crc32(reinterpret_cast<const uint8_t *>(s.body), s.body_len)));
    return buf;
}
std::string hex(const uint8_t *d, size_t n) {
    static const char *digits = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += digits[d[i] >> 4]; s += digits[d[i] & 15]; }
    return s;
}

struct Bench {
    gmr_t *reg;
    Authority auth;
    ManifestAuthority hooks;
    CommunicationAdapter a;
    comm_config_t config;
    explicit Bench(const comm_mapping_t *m, unsigned floor = 0, bool install = true, int32_t base = BASE) : reg(fx_registry(m)) {
        auth.principal = mw_principal;
        hooks.principal = principal_of;
        hooks.authorize = authorize;
        hooks.ctx = &auth;
        CHECK(a.set_rtu_manifest_mailbox_base(base) == COMM_OK);
        if (install) CHECK(a.set_manifest_authority(&hooks) == COMM_OK);
        CHECK(a.set_manifest_active_revision(floor));
        config = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
        CHECK(a.start(config, 0) == COMM_OK);
    }
    // One raw frame to the adapter; returns the response length (0 = silence).
    size_t exchange(uint64_t t, const uint8_t *f, size_t n, uint8_t *r, size_t cap) { return a.on_rtu_frame(t, f, n, r, cap); }

    // FC16 of `count` registers at `address`. Returns 0 on a normal echo, otherwise the exception code.
    int write_regs(uint64_t t, uint32_t address, const std::vector<uint16_t> &w) {
        uint8_t f[256], r[300];
        size_t n = 0;
        f[n++] = SLAVE; f[n++] = 16; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address;
        f[n++] = (uint8_t)(w.size() >> 8); f[n++] = (uint8_t)w.size(); f[n++] = (uint8_t)(2 * w.size());
        for (uint16_t v : w) { f[n++] = (uint8_t)(v >> 8); f[n++] = (uint8_t)v; }
        n = seal(f, n);
        const size_t out = exchange(t, f, n, r, sizeof r);
        if (out == 5 && (r[1] & 0x80)) return r[2];
        CHECK(out == 8 && r[1] == 16 && std::memcmp(r + 2, f + 2, 4) == 0);   // echo of address and quantity
        return out == 8 ? 0 : -1;
    }
    int write_single(uint64_t t, uint32_t address, uint16_t value) {
        uint8_t f[16], r[300];
        size_t n = 0;
        f[n++] = SLAVE; f[n++] = 6; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = (uint8_t)(value >> 8); f[n++] = (uint8_t)value;
        n = seal(f, n);
        const size_t out = exchange(t, f, n, r, sizeof r);
        if (out == 5 && (r[1] & 0x80)) return r[2];
        return 0;
    }
    // FC03/FC04; true and the words on success, otherwise `code` holds the exception.
    bool read(uint64_t t, uint8_t fc, uint32_t address, uint16_t count, std::vector<uint16_t> *words, uint8_t *code = nullptr) {
        uint8_t f[16], r[300];
        size_t n = 0;
        f[n++] = SLAVE; f[n++] = fc; f[n++] = (uint8_t)(address >> 8); f[n++] = (uint8_t)address; f[n++] = (uint8_t)(count >> 8); f[n++] = (uint8_t)count;
        n = seal(f, n);
        const size_t out = exchange(t, f, n, r, sizeof r);
        if (out == 5 && (r[1] & 0x80)) { if (code) *code = r[2]; return false; }
        CHECK(out == (size_t)(5 + 2 * count) && r[1] == fc && r[2] == 2 * count);
        if (out != (size_t)(5 + 2 * count)) return false;
        words->clear();
        for (int i = 0; i < count; i++) words->push_back((uint16_t)((r[3 + 2 * i] << 8) | r[4 + 2 * i]));
        return true;
    }
    uint8_t read_refused(uint64_t t, uint8_t fc, uint32_t address, uint16_t count) {
        std::vector<uint16_t> w;
        uint8_t code = 0;
        CHECK(!read(t, fc, address, count, &w, &code));
        return code;
    }

    static std::vector<uint16_t> request_words(int opcode, const std::string &bytes, int length = -1) {
        std::vector<uint16_t> w(REQ_WORDS, 0);
        w[0] = (uint16_t)opcode;
        for (size_t i = 0; i < bytes.size() && i < 96; i++) {
            const uint8_t b = (uint8_t)bytes[i];
            w[1 + i / 2] |= (i % 2 == 0) ? (uint16_t)(b << 8) : (uint16_t)b;
        }
        w[49] = (uint16_t)(length < 0 ? (int)bytes.size() : length);
        return w;
    }
    int send_op(int opcode, const std::string &bytes, uint64_t t = 0) { return write_regs(t, BASE, request_words(opcode, bytes)); }
    int send(const std::string &step, const std::string &bytes, uint64_t t = 0) { return send_op(opcode_of(step), bytes, t); }

    // The reply as a string, or "<denied:N>" when the read was refused. "" is "no reply".
    std::string reply(uint64_t t = 0) {
        std::vector<uint16_t> w;
        uint8_t code = 0;
        if (!read(t, 3, BASE + REPLY_AT, REPLY_WORDS, &w, &code)) return "<denied:" + std::to_string(code) + ">";
        CHECK(w[0] <= 64);
        std::string s;
        for (size_t i = 0; i < w[0] && i < 64; i++) s += (char)((i % 2 == 0) ? (w[1 + i / 2] >> 8) : (w[1 + i / 2] & 0xFF));
        for (size_t i = w[0]; i < 64; i++) CHECK((((i % 2 == 0) ? (w[1 + i / 2] >> 8) : (w[1 + i / 2] & 0xFF))) == 0);   // NUL padded
        return s;
    }
    // Request and its reply in one step.
    std::string ask(const std::string &step, const std::string &bytes, uint64_t t = 0) {
        CHECK(send(step, bytes, t) == 0);
        return reply(t);
    }
};

// Delivers the whole body of mw_sessions[0] as session `sid`, revision `rev`, ending with a successful commit.
void deliver(Bench &b, unsigned sid, unsigned rev) {
    const MwSession &s = mw_sessions[0];
    const std::string id = std::to_string(sid);
    CHECK_EQ(b.ask("begin", begin_for(s, sid, rev)), "v1;" + id + ";begin;ok");
    for (size_t off = 0; off < s.body_len; off += 24) {
        const size_t n = s.body_len - off < 24 ? s.body_len - off : 24;
        CHECK_EQ(b.ask("chunk", "v1;" + id + ";" + std::to_string(off) + ";" + hex(reinterpret_cast<const uint8_t *>(s.body) + off, n)),
                 "v1;" + id + ";chunk;ok");
    }
    CHECK_EQ(b.ask("commit", "v1;" + id), "v1;" + id + ";commit;ok");
}
}  // namespace

// Every fixture session through the real RTU ingress; the owner steps use the public handoff only. Same fixture, same
// replies as the MQTT ingress: the two transports carry identical ManifestWire frames.
static void fixture_sessions(const comm_mapping_t *m) {
    for (int s = 0; s < MW_SESSION_COUNT; s++) {
        Bench b(m, mw_sessions[s].revision_floor);
        for (int i = 0; i < MW_STEP_COUNT; i++) {
            const MwStep &st = mw_steps[i];
            if (st.session != s) continue;
            if (st.kind == 0) {
                CHECK(b.send(st.topic, st.payload) == 0);
                CHECK_EQ(b.reply(), st.reply);
            } else {
                ManifestJob job;
                CHECK(b.a.claim_manifest(0, &job));
                CHECK(job.length == mw_sessions[s].body_len && std::memcmp(job.data, mw_sessions[s].body, job.length) == 0);
                CHECK(job.principal == mw_principal);
                CHECK(b.a.finish_manifest(0, job, st.status));
                CHECK_EQ(b.reply(), st.reply);
            }
        }
    }
}

static void fixture_frame_rejections(const comm_mapping_t *m) {
    const MwSession &base = mw_sessions[0];
    for (int i = 0; i < MW_FRAME_COUNT; i++) {
        const MwFrame &f = mw_frames[i];
        Bench b(m);
        if (f.session_open) CHECK_EQ(b.ask("begin", begin_for(base, 7, 5)), "v1;7;begin;ok");
        const size_t n = std::strlen(f.payload);
        if (n == 0 || n > 96) {            // outside the mailbox's own 1..96 byte request: an exception, never a wire reply
            CHECK(b.send(f.topic, f.payload) == EX_VALUE);
            CHECK_EQ(b.reply(), f.session_open ? "v1;7;begin;ok" : "");
        } else {
            CHECK(b.send(f.topic, f.payload) == 0);
            CHECK_EQ(b.reply(), f.reply);
        }
        ManifestJob job;
        CHECK(!b.a.claim_manifest(0, &job));                      // nothing was committed by a rejected frame
    }
}

// Default deny: without an authority the mailbox does not exist and the injected hooks are never asked.
static void production_default_is_silent(const comm_mapping_t *m) {
    Bench off(m, 0, /*install=*/false);
    CHECK(off.send_op(OP_BEGIN, begin_for(mw_sessions[0], 7, 5)) == EX_ADDRESS);   // an unclaimed address, like any other
    CHECK(off.read_refused(0, 3, BASE + REPLY_AT, REPLY_WORDS) == EX_ADDRESS);
    ManifestJob job;
    CHECK(!off.a.claim_manifest(0, &job));
    CHECK(off.auth.principal_calls == 0);

    Bench no_base(m, 0, /*install=*/false, /*base=*/-1);        // a base alone, or nothing at all, never opens it
    CHECK(no_base.send_op(OP_BEGIN, "v1;7") == EX_ADDRESS);

    // An authority without a mailbox base on the RTU transport is refused at start (never a silent inert state).
    Authority au; au.principal = 1;
    ManifestAuthority h{principal_of, authorize, &au};
    CommunicationAdapter nobase;
    CHECK(nobase.set_manifest_authority(&h) == COMM_OK);
    comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};
    CHECK(nobase.start(rc, 0) == COMM_ERR_SETTING && !nobase.running());
    CHECK(nobase.set_rtu_manifest_mailbox_base(BASE) == COMM_OK);
    CHECK(nobase.start(rc, 0) == COMM_OK && nobase.running());

    CommunicationAdapter bad_hooks;                               // an incomplete authority is never installed
    ManifestAuthority no_principal{nullptr, authorize, &au}, no_authorize{principal_of, nullptr, &au};
    CHECK(bad_hooks.set_manifest_authority(&no_principal) == COMM_ERR_SETTING);
    CHECK(bad_hooks.set_manifest_authority(&no_authorize) == COMM_ERR_SETTING);
}

static void settings_are_validated(const comm_mapping_t *m) {
    CommunicationAdapter a;
    CHECK(a.set_rtu_manifest_mailbox_base(-2) == COMM_ERR_SETTING);
    CHECK(a.set_rtu_manifest_mailbox_base(0x10000) == COMM_ERR_SETTING);
    CHECK(a.set_rtu_manifest_mailbox_base(-1) == COMM_OK);
    CHECK(a.set_rtu_manifest_mailbox_base(0) == COMM_OK);
    CHECK(a.set_rtu_manifest_mailbox_base(0xFFFF) == COMM_OK);    // accepted as a number, refused by start() as a layout

    Authority au; au.principal = 1;
    ManifestAuthority h{principal_of, authorize, &au};
    CHECK(a.set_manifest_authority(&h) == COMM_OK);
    comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};
    CHECK(a.start(rc, 0) == COMM_ERR_LAYOUT && !a.running());     // 0xFFFF + 82 runs past the address space
    CHECK(a.set_rtu_manifest_mailbox_base(0xFFFF - SPAN + 1) == COMM_OK);
    CHECK(a.start(rc, 0) == COMM_OK);                              // the last register is exactly 0xFFFF
    CHECK(a.set_rtu_manifest_mailbox_base(0xFFFF - SPAN + 2) == COMM_OK);   // the base may change; start() decides
    CHECK(a.start(rc, 0) == COMM_ERR_LAYOUT && !a.running());      // one register past 0xFFFF
}

// The mailbox span must not touch the legacy bank (100..110 in the fixture), the directory window or a mapped value.
static void span_conflicts_are_refused_at_start(const comm_mapping_t *m) {
    Authority au; au.principal = 1;
    ManifestAuthority h{principal_of, authorize, &au};
    for (int32_t base : {100 - SPAN + 1, 100, 105, 110}) {         // every overlap of the bank, including one register
        CommunicationAdapter a;
        CHECK(a.set_manifest_authority(&h) == COMM_OK && a.set_rtu_manifest_mailbox_base(base) == COMM_OK);
        comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};
        CHECK(a.start(rc, 0) == COMM_ERR_LAYOUT && !a.running());
    }
    for (int32_t base : {111, 100 - SPAN}) {                       // directly adjacent is fine
        CommunicationAdapter a;
        CHECK(a.set_manifest_authority(&h) == COMM_OK && a.set_rtu_manifest_mailbox_base(base) == COMM_OK);
        comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};
        CHECK(a.start(rc, 0) == COMM_OK);
    }
    {   // directory window overlap (window of 16 + 105 * capacity words at 5000)
        gmr_t *reg = fx_registry(m);
        gmr_versions_t v{};
        CHECK(gmr_versions(reg, &v) == GMR_OK);
        const int32_t dir = 5000, dir_last = dir + 16 + 105 * (int32_t)v.capacity - 1;
        for (int32_t base : {dir - SPAN + 1, dir + 7, dir_last}) {
            CommunicationAdapter a;
            CHECK(a.set_manifest_authority(&h) == COMM_OK && a.set_rtu_manifest_mailbox_base(base) == COMM_OK && a.set_rtu_directory_base(dir) == COMM_OK);
            comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
            CHECK(a.start(rc, 0) == COMM_ERR_LAYOUT && !a.running());
        }
        for (int32_t base : {dir - SPAN, dir_last + 1}) {
            CommunicationAdapter a;
            CHECK(a.set_manifest_authority(&h) == COMM_OK && a.set_rtu_manifest_mailbox_base(base) == COMM_OK && a.set_rtu_directory_base(dir) == COMM_OK);
            comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
            CHECK(a.start(rc, 0) == COMM_OK);
        }
    }
    {   // a registry-mapped value inside the span
        gmr_t *reg = fx_registry(m);
        gmr_descriptor_t d{};
        std::snprintf(d.name, sizeof d.name, "mailbox_clash");
        std::snprintf(d.group, sizeof d.group, "mbox");
        std::snprintf(d.owner, sizeof d.owner, "test");
        d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_LOCAL | GMR_TRANSPORT; d.modbus_mapped = true;
        d.modbus_address = BASE + 40; d.modbus_words = 1; d.wire_type = GMR_WIRE_S16; d.word_order = GMR_WORDS_HIGH_FIRST;
        gmr_handle_t hd = 0;
        CHECK(gmr_register(reg, &d, &hd) == GMR_OK);
        CommunicationAdapter a;
        CHECK(a.set_manifest_authority(&h) == COMM_OK && a.set_rtu_manifest_mailbox_base(BASE) == COMM_OK);
        comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
        CHECK(a.start(rc, 0) == COMM_ERR_LAYOUT && !a.running());
    }
}

// The pure span query used by the configuration owner before boot and activation.
static void reserved_spans_include_the_mailbox(const comm_mapping_t *m) {
    comm_span_t out[3];
    size_t n = 0;
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, BASE, out, 3, &n) == COMM_OK);
    CHECK(n == 2 && out[0].kind == COMM_SPAN_RTU_LEGACY_BANK && out[1].kind == COMM_SPAN_RTU_MANIFEST_MAILBOX);
    CHECK(out[1].first == BASE && out[1].words == SPAN);
    CHECK(comm_rtu_reserved_spans_v2(m, 5000, 32, BASE, out, 3, &n) == COMM_OK && n == 3);
    CHECK(out[0].first < out[1].first && out[1].first < out[2].first);                    // sorted by address
    CHECK(comm_rtu_reserved_spans_v2(m, 5000, 32, 5000 + 105, out, 3, &n) == COMM_ERR_LAYOUT && n == 0);
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, 105, out, 3, &n) == COMM_ERR_LAYOUT && n == 0);
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, 0xFFFF, out, 3, &n) == COMM_ERR_LAYOUT && n == 0);
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, 0xFFFF - SPAN + 1, out, 3, &n) == COMM_OK && out[1].first + out[1].words - 1 == 0xFFFF);
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, -2, out, 3, &n) == COMM_ERR_SETTING);
    CHECK(comm_rtu_reserved_spans_v2(m, -1, 32, 0x10000, out, 3, &n) == COMM_ERR_SETTING);
    CHECK(comm_rtu_reserved_spans_v2(m, 5000, 32, BASE, out, 2, &n) == COMM_ERR_RANGE && n == 3);   // too small: the needed count
    // The v1 query is unchanged: no mailbox, two spans at most.
    CHECK(comm_rtu_reserved_spans(m, 5000, 32, out, 2, &n) == COMM_OK && n == 2);
}

// Shape of the one accepted write: exactly one FC16 of +0..49. Everything else is refused and changes nothing.
static void only_one_exact_write_is_accepted(const comm_mapping_t *m) {
    Bench b(m);
    const std::string begin = begin_for(mw_sessions[0], 7, 5);
    CHECK(b.write_single(0, BASE, OP_BEGIN) == EX_ADDRESS);                          // FC06 anywhere in the span
    CHECK(b.write_single(0, BASE + 49, 5) == EX_ADDRESS);
    CHECK(b.write_single(0, BASE + REPLY_AT, 0) == EX_ADDRESS);
    CHECK(b.write_single(0, BASE + SPAN - 1, 0) == EX_ADDRESS);

    std::vector<uint16_t> w = Bench::request_words(OP_BEGIN, begin);
    std::vector<uint16_t> shorter(w.begin(), w.begin() + 49), longer = w;
    longer.push_back(0);                                                             // 51 words: runs into the reply
    CHECK(b.write_regs(0, BASE, shorter) == EX_ADDRESS);                              // partial
    CHECK(b.write_regs(0, BASE, longer) == EX_ADDRESS);                               // overlaps the reply
    CHECK(b.write_regs(0, BASE + 1, std::vector<uint16_t>(w.begin() + 1, w.end())) == EX_ADDRESS);   // starts inside
    CHECK(b.write_regs(0, BASE - 1, std::vector<uint16_t>(2, 0)) == EX_ADDRESS);      // straddles the start of the span
    CHECK(b.write_regs(0, BASE + REPLY_AT, std::vector<uint16_t>(33, 0)) == EX_ADDRESS);   // the reply is read only
    CHECK(b.write_regs(0, BASE + 49, std::vector<uint16_t>(2, 0)) == EX_ADDRESS);     // length + reply length
    std::vector<uint16_t> whole(SPAN, 0);
    CHECK(b.write_regs(0, BASE, whole) == EX_VALUE);                                  // the whole span: past the frame's write limit
    CHECK(b.write_regs(0, BASE + SPAN - 1, std::vector<uint16_t>(2, 0)) == EX_ADDRESS);   // runs out of the span

    CHECK(b.auth.principal_calls == 0);                                              // none of the refused writes asked anybody
    CHECK_EQ(b.reply(), "");                                                         // nothing produced a reply
    CHECK_EQ(b.ask("chunk", "v1;7;0;00"), "v1;7;chunk;err;no_session");              // and nothing opened a session
}

static void malformed_requests_are_exceptions_not_replies(const comm_mapping_t *m) {
    Bench b(m);
    const std::string begin = begin_for(mw_sessions[0], 7, 5);
    for (int op : {0, 5, 0x100, 0xFFFF}) CHECK(b.write_regs(0, BASE, Bench::request_words(op, begin)) == EX_VALUE);
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_BEGIN, begin, 0)) == EX_VALUE);       // length 0
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_BEGIN, begin, 97)) == EX_VALUE);      // length past the buffer
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_BEGIN, begin, 0xFFFF)) == EX_VALUE);
    {   // non-zero padding after the declared length, in the middle and in the last word
        std::vector<uint16_t> w = Bench::request_words(OP_BEGIN, begin);
        w[30] = 0x0100;
        CHECK(b.write_regs(0, BASE, w) == EX_VALUE);
        w = Bench::request_words(OP_BEGIN, begin);
        w[48] = 0x0001;
        CHECK(b.write_regs(0, BASE, w) == EX_VALUE);
        w = Bench::request_words(OP_BEGIN, "v1;7");                                          // 4 bytes: the 3rd word is all padding
        w[3] |= 0x0001;
        CHECK(b.write_regs(0, BASE, w) == EX_VALUE);
        w = Bench::request_words(OP_BEGIN, "v1;");                                           // odd length: the low byte of the last used word is padding
        w[2] |= 0x0001;
        CHECK(b.write_regs(0, BASE, w) == EX_VALUE);
    }
    CHECK(b.auth.principal_calls == 0);                                                      // refused before anybody is asked
    CHECK_EQ(b.reply(), "");
    ManifestJob job;
    CHECK(!b.a.claim_manifest(0, &job));
    CHECK_EQ(b.ask("begin", begin), "v1;7;begin;ok");                                         // and the session is still free

    // A frame that is shaped correctly but lexically invalid is the wire's business: a reply, not an exception.
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_COMMIT, "V1;7")) == 0);
    CHECK_EQ(b.reply(), "v1;0;commit;err;bad_request");
    std::string high(1, (char)0xE9);                                                          // a byte above 0x7F is ambiguous input
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_ABORT, high)) == 0);
    CHECK_EQ(b.reply(), "v1;0;abort;err;bad_request");
    CHECK(b.write_regs(0, BASE, Bench::request_words(OP_ABORT, std::string(96, 'a'))) == 0);   // the largest accepted request
    CHECK_EQ(b.reply(), "v1;0;abort;err;bad_request");
    CHECK_EQ(b.ask("abort", "v1;7"), "v1;7;abort;ok");
}

static void the_reply_window_is_read_only_and_coherent(const comm_mapping_t *m) {
    Bench b(m);
    std::vector<uint16_t> w;
    CHECK(b.read(0, 3, BASE + REPLY_AT, REPLY_WORDS, &w) && w.size() == 33);
    for (uint16_t v : w) CHECK(v == 0);                                                      // no reply: length 0, bytes 0
    CHECK(b.read_refused(0, 4, BASE + REPLY_AT, REPLY_WORDS) == EX_FUNCTION);                // FC04 is not offered
    CHECK(b.read_refused(0, 3, BASE, 1) == EX_ADDRESS);                                      // the request area is write only
    CHECK(b.read_refused(0, 3, BASE, REQ_WORDS) == EX_ADDRESS);
    CHECK(b.read_refused(0, 3, BASE + 49, 2) == EX_ADDRESS);                                 // straddles request and reply
    CHECK(b.read_refused(0, 3, BASE + REPLY_AT, REPLY_WORDS + 1) == EX_ADDRESS);             // runs past the span
    CHECK(b.read_refused(0, 3, BASE + SPAN, 1) == EX_ADDRESS);                               // beyond the span: unmapped
    CHECK(b.read_refused(0, 3, BASE - 1, 2) == EX_ADDRESS);                                  // straddles the start
    CHECK(b.read_refused(0, 3, BASE + REPLY_AT, 0) == EX_VALUE);                             // count 0 is a value error
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    CHECK(b.read(0, 3, BASE + REPLY_AT, 1, &w) && w[0] == 13);                               // the length alone
    CHECK(b.read(0, 3, BASE + REPLY_AT + 1, 2, &w) && w[0] == (('v' << 8) | '1'));           // a part of the bytes, high byte first
    CHECK(b.read(0, 3, BASE + SPAN - 1, 1, &w));                                             // the last register
    // The reply of ONE request is replaced as a whole by the next one: never a mix of two replies.
    CHECK_EQ(b.ask("abort", "v1;7"), "v1;7;abort;ok");
    CHECK(b.read(0, 3, BASE + REPLY_AT, REPLY_WORDS, &w));
    CHECK(w[0] == 13);
    for (size_t i = 13; i < 64; i++) CHECK((i % 2 == 0 ? w[1 + i / 2] >> 8 : w[1 + i / 2] & 0xFF) == 0);
}

static void authentication_is_injected_and_per_request(const comm_mapping_t *m) {
    Bench b(m);
    b.auth.principal = 0;                                                                    // unauthenticated ingress
    CHECK(b.send("begin", begin_for(mw_sessions[0], 7, 5)) == 0);
    CHECK(b.auth.last_transport == COMM_TRANSPORT_MODBUS_RTU);                               // the hook learns which ingress it judges
    b.auth.principal = mw_principal;
    CHECK_EQ(b.reply(), "<denied:2>");                                                       // an unauthenticated requester has no reply to read
    ManifestJob job;
    CHECK(!b.a.claim_manifest(0, &job));
    b.auth.principal = mw_principal;
    b.auth.denied = mw_principal;                                                             // authenticated but not permitted
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;err;unauthorized");
    b.auth.denied = 0;
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    b.auth.principal = mw_principal + 1;                                                      // another principal cannot continue it
    CHECK_EQ(b.ask("chunk", "v1;7;0;00"), "v1;7;chunk;err;unauthorized");
    b.auth.principal = mw_principal;
    CHECK_EQ(b.ask("abort", "v1;7"), "v1;7;abort;ok");
}

// The reply belongs to the principal that made the request: another principal, or none, is refused (and counted).
static void a_reply_is_only_for_its_principal(const comm_mapping_t *m) {
    Bench b(m);
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    const comm_diagnostics_t before = b.a.diagnostics(0);
    b.auth.principal = mw_principal + 1;
    CHECK_EQ(b.reply(), "<denied:2>");
    b.auth.principal = 0;
    CHECK_EQ(b.reply(), "<denied:2>");
    CHECK(b.a.diagnostics(0).rtu_mailbox_denied == before.rtu_mailbox_denied + 2);
    b.auth.principal = mw_principal;
    CHECK_EQ(b.reply(), "v1;7;begin;ok");                                                    // reading does not consume it
    CHECK_EQ(b.reply(), "v1;7;begin;ok");
}

static void applied_only_after_the_owner_confirms(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    CHECK_EQ(b.reply(), "v1;7;commit;ok");                                                   // committed is not applied
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 8, 6)), "v1;8;begin;err;busy");        // no input while the owner activates
    CHECK_EQ(b.ask("abort", "v1;7"), "v1;7;abort;err;busy");
    CHECK(b.a.finish_manifest(0, job, 0));
    CHECK_EQ(b.reply(), "v1;7;applied;ok");
    CHECK(!b.a.finish_manifest(0, job, 0));                                                  // a stale job cannot finish twice
    CHECK_EQ(b.reply(), "v1;7;applied;ok");
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 9, 5)), "v1;9;begin;err;stale");       // the floor advanced to 5
}

static void failed_activation_is_reported_and_does_not_advance_the_floor(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK(b.a.finish_manifest(0, job, -1));
    CHECK_EQ(b.reply(), "v1;7;applied;err;apply_failed");
    deliver(b, 8, 5);                                                                        // same revision again: the floor did not move
}

// The applied/failed answer is addressed to the requester that delivered the manifest, not to whoever reads next.
static void an_applied_reply_is_bound_to_the_delivering_principal(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK(b.a.finish_manifest(0, job, 0));
    b.auth.principal = mw_principal + 1;
    CHECK_EQ(b.reply(), "<denied:2>");
    b.auth.principal = mw_principal;
    CHECK_EQ(b.reply(), "v1;7;applied;ok");
}

// stop() while the owner is activating: recorded, never acknowledged, restart refused until it ends.
static void stop_during_apply_is_fenced(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK(b.a.stop(1));
    CHECK(b.a.start(b.config, 2) == COMM_ERR_SETTING && !b.a.running());                    // never reconfigure under an open activation
    CHECK(b.a.finish_manifest(2, job, 0));
    CHECK(b.a.start(b.config, 3) == COMM_OK);
    CHECK_EQ(b.reply(3), "");                                                                // the old run's answer is never shown
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 9, 5), 3), "v1;9;begin;err;stale");   // but the activation counted
    ManifestJob none;
    CHECK(!b.a.claim_manifest(3, &none));
}

static void a_restart_forgets_every_session_and_reply(const comm_mapping_t *m) {
    Bench b(m);
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    CHECK(b.a.stop(1));
    CHECK(b.a.start(b.config, 2) == COMM_OK);
    CHECK_EQ(b.reply(2), "");
    CHECK_EQ(b.ask("chunk", "v1;7;0;00", 2), "v1;7;chunk;err;no_session");
}

static void a_stopped_adapter_is_silent(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.a.stop(1));
    uint8_t r[300];
    const std::vector<uint16_t> w = Bench::request_words(OP_BEGIN, "v1;7");
    uint8_t f[256];
    size_t n = 0;
    f[n++] = SLAVE; f[n++] = 16; f[n++] = (uint8_t)(BASE >> 8); f[n++] = (uint8_t)BASE; f[n++] = 0; f[n++] = REQ_WORDS; f[n++] = 2 * REQ_WORDS;
    for (uint16_t v : w) { f[n++] = (uint8_t)(v >> 8); f[n++] = (uint8_t)v; }
    n = seal(f, n);
    CHECK(b.exchange(1, f, n, r, sizeof r) == 0);
    ManifestJob job;
    CHECK(!b.a.claim_manifest(1, &job));
}

// The MQTT transport has no mailbox: the setting is inert there and the RTU address is not claimed.
static void the_mqtt_transport_ignores_the_mailbox(const comm_mapping_t *m) {
    Authority au; au.principal = 1;
    ManifestAuthority h{principal_of, authorize, &au};
    CommunicationAdapter a;
    CHECK(a.set_manifest_authority(&h) == COMM_OK);
    CHECK(a.set_named_mqtt_prefix("bench/hmi") == COMM_OK);
    CHECK(a.set_rtu_manifest_mailbox_base(BASE) == COMM_OK);
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, fx_registry(m)};
    CHECK(a.start(c, 0) == COMM_OK);
    uint8_t r[16], f[8] = {SLAVE, 3, (uint8_t)((BASE + 50) >> 8), (uint8_t)(BASE + 50), 0, 1, 0, 0};
    CHECK(a.on_rtu_frame(0, f, seal(f, 6), r, sizeof r) == 0);                               // RTU input to the MQTT transport
    CHECK(au.principal_calls == 0);
}

// Host-only revision interposition: the production registry remains real, including its revision increments.
static gmr_t *race_registry = nullptr;
static int race_countdown = 0;
static gmr_descriptor_t race_descriptor{};
static bool race_query_failure = false;

extern "C" gmr_result_t hmi_test_real_gmr_versions(gmr_t *, gmr_versions_t *);
extern "C" gmr_result_t gmr_versions(gmr_t *r, gmr_versions_t *out) {
    if (r == race_registry && --race_countdown == 0) {
        race_registry = nullptr;
        if (race_query_failure) return GMR_BAD_ARGUMENT;
        gmr_handle_t handle = 0;
        CHECK(gmr_register(r, &race_descriptor, &handle) == GMR_OK);
    }
    return hmi_test_real_gmr_versions(r, out);
}

static gmr_descriptor_t revision_entity(const char *name, uint16_t address) {
    gmr_descriptor_t d{};
    std::snprintf(d.name, sizeof d.name, "%s", name);
    std::snprintf(d.group, sizeof d.group, "mbox");
    std::snprintf(d.owner, sizeof d.owner, "test");
    d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_LOCAL | GMR_TRANSPORT;
    d.modbus_mapped = true; d.modbus_address = address; d.modbus_words = 1;
    d.wire_type = GMR_WIRE_S16; d.word_order = GMR_WORDS_HIGH_FIRST;
    return d;
}

// After a previously clear layout, change the registry just before the scan's final revision query.
static void unverified_revision_closes_mailbox(const comm_mapping_t *m) {
    for (bool read : {false, true}) {
        for (bool collision : {false, true}) {
            Bench b(m);
            CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
            gmr_handle_t handle = 0;
            const auto unrelated = revision_entity("unrelated", BASE + SPAN + 1);
            CHECK(gmr_register(b.reg, &unrelated, &handle) == GMR_OK);
            race_descriptor = revision_entity("raced", collision ? BASE + 20 : BASE + SPAN + 2);
            race_query_failure = false;
            race_countdown = 2;
            race_registry = b.reg;
            const int calls = b.auth.principal_calls;
            if (read) CHECK(b.read_refused(1, 3, BASE + REPLY_AT, 1) == EX_FAILURE);
            else CHECK(b.send_op(OP_ABORT, "v1;7", 1) == EX_ADDRESS);
            CHECK(race_registry == nullptr);
            race_registry = nullptr;
            CHECK(b.auth.principal_calls == calls);
            CHECK(b.a.diagnostics(1).rtu_mailbox_layout_fault == 1);
            // The next stable scan either confirms the collision or reopens the span.
            b.a.tick(2);
            CHECK(b.a.diagnostics(2).rtu_mailbox_layout_fault == (collision ? 1 : 0));
            if (collision) CHECK(b.send_op(OP_ABORT, "v1;7", 2) == EX_ADDRESS);
            else CHECK_EQ(b.ask("abort", "v1;7", 2), "v1;7;abort;ok");
        }
    }
    for (int query : {1, 2}) {
        Bench b(m);
        CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
        const auto unrelated = revision_entity("unrelated", BASE + SPAN + 1);
        gmr_handle_t handle = 0;
        CHECK(gmr_register(b.reg, &unrelated, &handle) == GMR_OK);
        race_registry = b.reg;
        race_countdown = query;
        race_query_failure = true;
        CHECK(b.read_refused(1, 3, BASE + REPLY_AT, 1) == EX_FAILURE);
        CHECK(race_registry == nullptr);
        race_registry = nullptr;
        CHECK(b.a.diagnostics(1).rtu_mailbox_layout_fault == 1);
        CHECK_EQ(b.reply(2), "v1;7;begin;ok");
        CHECK(b.a.diagnostics(2).rtu_mailbox_layout_fault == 0);
    }
}

// A mapped value registered after start must never be shadowed by the mailbox: the span closes and says so.
static void a_late_collision_closes_the_mailbox(const comm_mapping_t *m) {
    Bench b(m);
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    gmr_descriptor_t d{};
    std::snprintf(d.name, sizeof d.name, "late_clash");
    std::snprintf(d.group, sizeof d.group, "mbox");
    std::snprintf(d.owner, sizeof d.owner, "test");
    d.type = GMR_F64; d.read_mask = GMR_LOCAL | GMR_TRANSPORT; d.write_mask = GMR_LOCAL | GMR_TRANSPORT; d.modbus_mapped = true;
        d.modbus_address = BASE + 20; d.modbus_words = 1; d.wire_type = GMR_WIRE_S16; d.word_order = GMR_WORDS_HIGH_FIRST;
    gmr_handle_t hd = 0;
    CHECK(gmr_register(b.reg, &d, &hd) == GMR_OK);
    b.a.tick(1);                                                                             // detected without a request
    CHECK(b.a.diagnostics(1).rtu_mailbox_layout_fault == 1);
    CHECK(b.send_op(OP_ABORT, "v1;7", 1) == EX_ADDRESS);
    CHECK(b.read_refused(1, 3, BASE + REPLY_AT, REPLY_WORDS) == EX_FAILURE);
    CHECK(b.a.diagnostics(1).rtu_mailbox_faults >= 2);
    ManifestJob job;
    CHECK(!b.a.claim_manifest(1, &job));
    // The conflicting words are not served by the mapped path either: the window stays closed as a whole.
    CHECK(b.read_refused(1, 3, BASE + 20, 1) == EX_FAILURE);
}

static void counters_describe_what_happened(const comm_mapping_t *m) {
    Bench b(m);
    comm_diagnostics_t d = b.a.diagnostics(0);
    CHECK(d.rtu_mailbox_requests == 0 && d.rtu_mailbox_reply_reads == 0 && d.rtu_mailbox_denied == 0 && d.rtu_mailbox_layout_fault == 0);
    CHECK_EQ(b.ask("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    d = b.a.diagnostics(0);
    CHECK(d.rtu_mailbox_requests == 1 && d.rtu_mailbox_reply_reads == 1 && d.rtu_mailbox_denied == 0);
    CHECK(b.send_op(OP_BEGIN, "v1;7", 0) == 0);
    CHECK(b.write_single(0, BASE, 1) == EX_ADDRESS);
    d = b.a.diagnostics(0);
    CHECK(d.rtu_mailbox_requests == 2 && d.rtu_mailbox_denied == 1);
}

int run_rtu_mailbox_cases(const comm_mapping_t *m) {
    bad = 0;
    fixture_sessions(m);
    fixture_frame_rejections(m);
    production_default_is_silent(m);
    settings_are_validated(m);
    span_conflicts_are_refused_at_start(m);
    reserved_spans_include_the_mailbox(m);
    only_one_exact_write_is_accepted(m);
    malformed_requests_are_exceptions_not_replies(m);
    the_reply_window_is_read_only_and_coherent(m);
    authentication_is_injected_and_per_request(m);
    a_reply_is_only_for_its_principal(m);
    applied_only_after_the_owner_confirms(m);
    failed_activation_is_reported_and_does_not_advance_the_floor(m);
    an_applied_reply_is_bound_to_the_delivering_principal(m);
    stop_during_apply_is_fenced(m);
    a_restart_forgets_every_session_and_reply(m);
    a_stopped_adapter_is_silent(m);
    the_mqtt_transport_ignores_the_mailbox(m);
    a_late_collision_closes_the_mailbox(m);
    unverified_revision_closes_mailbox(m);
    counters_describe_what_happened(m);
    return bad;
}
