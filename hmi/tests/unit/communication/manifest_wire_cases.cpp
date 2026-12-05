// Staged manifest delivery wire framing (#71) against the merged state machine and an INJECTED owner.
// The shared fixture shared/fixtures/communication/v1/manifest_delivery.json is the contract: sessions, frame
// rejections and the manifest body grammar. Communication frames and delivers OPAQUE bytes; it never decodes a body
// (the configuration owner does, against the trusted schema), so even bodies the grammar rejects arrive unchanged.
// No topic is subscribed, nothing is connected to a transport, and the principal is injected: this is host test only.
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_manifest_wire.h"
#include "communication_types.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL manifest_wire_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)
#define CHECK_EQ(a, b) do { const std::string va_ = (a), vb_ = (b); if (va_ != vb_) { std::fprintf(stderr, "FAIL manifest_wire_cases.cpp:%d: '%s' != '%s'\n", __LINE__, va_.c_str(), vb_.c_str()); bad++; } } while (0)

using namespace smarthome;

namespace {
const size_t kChunk = COMM_MANIFEST_MAX_CHUNK;
struct Ctx { bool allow = true; uint32_t deny_principal = 0; };
bool authorize(void *c, StageOp, uint32_t principal) {
    Ctx *x = static_cast<Ctx *>(c);
    return x->allow && x->deny_principal != principal;
}

struct Rig {
    Ctx ctx;
    ManifestWire wire;
    Rig(unsigned floor = 0) {
        wire.stage().configure(true, StageHooks{authorize, &ctx}, StageLimits{});
        wire.stage().set_active_revision(floor);
    }
    std::string send(const char *topic, const char *payload, bool *handled = nullptr) {
        WireReply r;
        const bool h = wire.on_message(0, mw_principal, topic, reinterpret_cast<const uint8_t *>(payload), std::strlen(payload), &r);
        if (handled) *handled = h;
        return h ? std::string(r.text, r.length) : std::string();
    }
};

std::string hex(const uint8_t *d, size_t n) {
    static const char *digits = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += digits[d[i] >> 4]; s += digits[d[i] & 15]; }
    return s;
}
}  // namespace

// The fixture's sessions, step by step, with the owner steps run OUTSIDE the wire (claim, activate, finish).
static void fixture_sessions() {
    for (int s = 0; s < MW_SESSION_COUNT; s++) {
        Rig r(mw_sessions[s].revision_floor);
        for (int i = 0; i < MW_STEP_COUNT; i++) {
            const MwStep &st = mw_steps[i];
            if (st.session != s) continue;
            if (st.kind == 0) {
                bool handled = false;
                CHECK_EQ(r.send(st.topic, st.payload, &handled), st.reply);
                CHECK(handled);
            } else {
                StageJob job;
                CHECK(r.wire.claim_apply(0, &job) == StageResult::OK);
                CHECK(job.length == mw_sessions[s].body_len);
                CHECK(job.length == mw_sessions[s].body_len && std::memcmp(job.data, mw_sessions[s].body, job.length) == 0);
                WireReply reply;
                r.wire.finish_apply(job, st.status, &reply);
                CHECK_EQ(std::string(reply.text, reply.length), st.reply);
            }
        }
    }
}

static void fixture_frame_rejections() {
    const MwSession &base = mw_sessions[0];
    char begin[96];
    std::snprintf(begin, sizeof begin, "v1;7;5;%zu;%08x", base.body_len,
                  static_cast<unsigned>(manifest_crc32(reinterpret_cast<const uint8_t *>(base.body), base.body_len)));
    for (int i = 0; i < MW_FRAME_COUNT; i++) {
        const MwFrame &f = mw_frames[i];
        Rig r;
        if (f.session_open) CHECK_EQ(r.send("begin", begin), "v1;7;begin;ok");
        const StageState before = r.wire.stage().state();
        const size_t received = r.wire.stage().received();
        bool handled = false;
        CHECK_EQ(r.send(f.topic, f.payload, &handled), f.reply);
        CHECK(handled);
        CHECK(r.wire.stage().state() == before || std::strcmp(f.topic, "begin") != 0);   // a rejected frame leaves an open session alone
        CHECK(r.wire.stage().received() == received);
    }
}

// Every fixture body, valid or not, is delivered byte for byte: communication does not interpret it.
static void bodies_are_opaque() {
    for (int i = 0; i < MW_BODY_COUNT; i++) {
        const MwBody &b = mw_bodies[i];
        Rig r;
        const uint8_t *bytes = reinterpret_cast<const uint8_t *>(b.text);
        char begin[96];
        std::snprintf(begin, sizeof begin, "v1;21;9;%zu;%08x", b.length, static_cast<unsigned>(manifest_crc32(bytes, b.length)));
        if (b.length == 0) {                                       // an empty body cannot be framed at all
            CHECK_EQ(r.send("begin", begin), "v1;21;begin;err;bad_request");
            continue;
        }
        CHECK_EQ(r.send("begin", begin), "v1;21;begin;ok");
        for (size_t off = 0; off < b.length; off += kChunk) {
            const size_t n = b.length - off < kChunk ? b.length - off : kChunk;
            const std::string frame = "v1;21;" + std::to_string(off) + ";" + hex(bytes + off, n);
            CHECK_EQ(r.send("chunk", frame.c_str()), "v1;21;chunk;ok");
        }
        CHECK_EQ(r.send("commit", "v1;21"), "v1;21;commit;ok");
        StageJob job;
        CHECK(r.wire.claim_apply(0, &job) == StageResult::OK);
        CHECK(job.length == b.length && std::memcmp(job.data, b.text, b.length) == 0);
        WireReply reply;
        r.wire.finish_apply(job, 0, &reply);
        CHECK_EQ(std::string(reply.text, reply.length), "v1;21;applied;ok");
    }
}

static void applied_only_after_the_owner_confirms() {
    Rig r;
    const MwSession &s = mw_sessions[0];
    char begin[96];
    std::snprintf(begin, sizeof begin, "v1;7;5;%zu;%08x", s.body_len,
                  static_cast<unsigned>(manifest_crc32(reinterpret_cast<const uint8_t *>(s.body), s.body_len)));
    CHECK_EQ(r.send("begin", begin), "v1;7;begin;ok");
    for (size_t off = 0; off < s.body_len; off += kChunk) {
        const size_t n = s.body_len - off < kChunk ? s.body_len - off : kChunk;
        const std::string frame = "v1;7;" + std::to_string(off) + ";" + hex(reinterpret_cast<const uint8_t *>(s.body) + off, n);
        CHECK_EQ(r.send("chunk", frame.c_str()), "v1;7;chunk;ok");
    }
    CHECK_EQ(r.send("commit", "v1;7"), "v1;7;commit;ok");
    CHECK(r.wire.stage().state() == StageState::READY);          // committed is not applied: no applied reply exists yet
    StageJob job;
    CHECK(r.wire.claim_apply(0, &job) == StageResult::OK);
    CHECK_EQ(r.send("begin", begin), "v1;7;begin;err;busy");     // no transport input while the owner activates
    CHECK_EQ(r.send("chunk", "v1;7;0;00"), "v1;7;chunk;err;busy");
    CHECK_EQ(r.send("abort", "v1;7"), "v1;7;abort;err;busy");
    WireReply reply;
    CHECK(r.wire.finish_apply(job, 0, &reply) == StageResult::OK);
    CHECK_EQ(std::string(reply.text, reply.length), "v1;7;applied;ok");
    CHECK(r.wire.stage().active_revision() == 5);
    CHECK(!r.wire.stage().take_ack(mw_principal, 7, nullptr));  // the confirmation was consumed when it was formatted
}

static void disabled_and_unauthorized() {
    ManifestWire off;                                            // never configured: fail closed
    WireReply r;
    CHECK(off.on_message(0, mw_principal, "begin", reinterpret_cast<const uint8_t *>("v1;7;5;4;00000000"), 17, &r));
    CHECK_EQ(std::string(r.text, r.length), "v1;7;begin;err;disabled");
    StageJob job;
    CHECK(off.claim_apply(0, &job) == StageResult::DISABLED);
    Rig denied;
    denied.ctx.deny_principal = mw_principal;
    CHECK_EQ(denied.send("begin", "v1;7;5;4;00000000"), "v1;7;begin;err;unauthorized");
    CHECK_EQ(denied.send("chunk", "v1;7;0;00"), "v1;7;chunk;err;unauthorized");
    Rig other;                                                   // a different principal cannot touch another's session
    CHECK_EQ(other.send("begin", "v1;7;5;4;00000000"), "v1;7;begin;ok");
    WireReply x;
    CHECK(other.wire.on_message(0, mw_principal + 1, "chunk", reinterpret_cast<const uint8_t *>("v1;7;0;00"), 9, &x));
    CHECK_EQ(std::string(x.text, x.length), "v1;7;chunk;err;unauthorized");
    CHECK(other.wire.on_message(0, 0, "chunk", reinterpret_cast<const uint8_t *>("v1;7;0;00"), 9, &x));   // principal 0 is no principal
    CHECK_EQ(std::string(x.text, x.length), "v1;7;chunk;err;bad_request");
}

static void unknown_topics_are_not_ours() {
    Rig r;
    bool handled = true;
    CHECK_EQ(r.send("ack", "v1;7", &handled), "");               // the reply topic is never a request
    CHECK(!handled);
    r.send("", "v1;7", &handled);
    CHECK(!handled);
    r.send("Begin", "v1;7", &handled);                           // case sensitive
    CHECK(!handled);
    r.send("begin ", "v1;7", &handled);
    CHECK(!handled);
    WireReply w;
    CHECK(!r.wire.on_message(0, mw_principal, nullptr, nullptr, 0, &w));
    CHECK(!r.wire.on_message(0, mw_principal, "begin", nullptr, 4, &w) || std::string(w.text, w.length) == "v1;0;begin;err;bad_request");
    CHECK(!r.wire.on_message(0, mw_principal, "begin", reinterpret_cast<const uint8_t *>("v1"), 2, nullptr));
}

static void replies_are_bounded() {
    Rig r;
    const char *worst = "v1;4294967295;18446744073709551615;2048;ffffffff";
    WireReply w;
    CHECK(r.wire.on_message(0, mw_principal, "begin", reinterpret_cast<const uint8_t *>(worst), std::strlen(worst), &w));
    CHECK(w.length < COMM_MANIFEST_REPLY_MAX);
    CHECK(w.text[w.length] == '\0');
    CHECK_EQ(std::string(w.text, w.length), "v1;4294967295;begin;ok");
}

static void fixture_numbers_agree_with_the_crc() {
    // The fixture's literal CRC (computed by Python's zlib) must equal the firmware CRC: producer and consumer agree.
    const MwSession &s = mw_sessions[0];
    char expect[16];
    std::snprintf(expect, sizeof expect, "%08x", static_cast<unsigned>(manifest_crc32(reinterpret_cast<const uint8_t *>(s.body), s.body_len)));
    const std::string begin_payload = mw_steps[0].payload;
    CHECK(begin_payload.find(expect) != std::string::npos);
}

int run_manifest_wire_cases(const comm_mapping_t *) {
    bad = 0;
    fixture_numbers_agree_with_the_crc();
    fixture_sessions();
    fixture_frame_rejections();
    bodies_are_opaque();
    applied_only_after_the_owner_confirms();
    disabled_and_unauthorized();
    unknown_topics_are_not_ours();
    replies_are_bounded();
    return bad;
}
