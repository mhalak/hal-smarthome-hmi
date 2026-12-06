// Staged manifest delivery through the REAL adapter MQTT ingress (#71, PR A). The shared fixture
// shared/fixtures/communication/v1/manifest_delivery.json is run through CommunicationAdapter::on_mqtt_message with an
// INJECTED authority, and the owner steps (claim, activate, finish) go through the public handoff. Communication still
// decodes nothing: the body arrives as opaque bytes. Production default stays silent (no authority, no subscription).
// Host tests only: no real address, credential or equipment is involved.
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "communication_manifest_handoff.h"
#include "communication_manifest_stage.h"   // private: only the CRC helper, to build begin frames
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL manifest_ingress_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)
#define CHECK_EQ(a, b) do { const std::string va_ = (a), vb_ = (b); if (va_ != vb_) { std::fprintf(stderr, "FAIL manifest_ingress_cases.cpp:%d: '%s' != '%s'\n", __LINE__, va_.c_str(), vb_.c_str()); bad++; } } while (0)

using namespace smarthome;

namespace {
const char *kPrefix = "bench/hmi";
const std::string kRoot = std::string(kPrefix) + "/_mgmt/manifest/";

struct Authority {
    uint32_t principal = 0;          // 0: the ingress is not authenticated
    uint32_t denied = 0;             // this principal is refused by authorize
    int principal_calls = 0;
};
uint32_t principal_of(void *c, comm_transport_t) { Authority *a = static_cast<Authority *>(c); a->principal_calls++; return a->principal; }
bool authorize(void *c, ManifestOp, uint32_t principal) { return static_cast<Authority *>(c)->denied != principal; }

struct Bench {
    gmr_t *reg;
    Authority auth;
    ManifestAuthority hooks;
    CommunicationAdapter a;
    explicit Bench(const comm_mapping_t *m, unsigned floor = 0, bool install = true, bool connect = true) : reg(fx_registry(m)) {
        auth.principal = mw_principal;
        hooks.principal = principal_of;
        hooks.authorize = authorize;
        hooks.ctx = &auth;
        CHECK(a.set_named_mqtt_prefix(kPrefix) == COMM_OK);
        if (install) CHECK(a.set_manifest_authority(&hooks) == COMM_OK);
        CHECK(a.set_manifest_active_revision(floor));
        comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        if (connect) a.on_mqtt_connection(0, true);
    }
    // One request; "" when no reply was produced. The reply topic is always the fixed reply topic.
    std::string send(const char *step, const std::string &payload, bool retained = false, uint64_t now = 0, bool *accepted = nullptr) {
        const bool ok = a.on_mqtt_message(now, (kRoot + step).c_str(), reinterpret_cast<const uint8_t *>(payload.data()), payload.size(), retained);
        if (accepted) *accepted = ok;
        return take();
    }
    std::string take() {
        comm_mqtt_reply_t r;
        if (!a.take_mqtt_reply(&r)) return "";
        CHECK_EQ(r.topic, kRoot + "reply");
        CHECK(r.length == std::strlen(r.payload) && r.length < COMM_MQTT_REPLY_PAYLOAD_MAX);
        return std::string(r.payload, r.length);
    }
};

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
// Delivers the whole body of mw_sessions[0] as session `sid`, revision `rev`, ending with a successful commit.
void deliver(Bench &b, unsigned sid, unsigned rev) {
    const MwSession &s = mw_sessions[0];
    const std::string id = std::to_string(sid);
    CHECK_EQ(b.send("begin", begin_for(s, sid, rev)), "v1;" + id + ";begin;ok");
    for (size_t off = 0; off < s.body_len; off += 24) {
        const size_t n = s.body_len - off < 24 ? s.body_len - off : 24;
        CHECK_EQ(b.send("chunk", "v1;" + id + ";" + std::to_string(off) + ";" + hex(reinterpret_cast<const uint8_t *>(s.body) + off, n)),
                 "v1;" + id + ";chunk;ok");
    }
    CHECK_EQ(b.send("commit", "v1;" + id), "v1;" + id + ";commit;ok");
}
}  // namespace

// Every fixture session through the real ingress; the owner steps use the public handoff only.
static void fixture_sessions(const comm_mapping_t *m) {
    for (int s = 0; s < MW_SESSION_COUNT; s++) {
        Bench b(m, mw_sessions[s].revision_floor);
        for (int i = 0; i < MW_STEP_COUNT; i++) {
            const MwStep &st = mw_steps[i];
            if (st.session != s) continue;
            if (st.kind == 0) {
                bool accepted = false;
                CHECK_EQ(b.send(st.topic, st.payload, false, 0, &accepted), st.reply);
                CHECK(accepted);
            } else {
                ManifestJob job;
                CHECK(b.a.claim_manifest(0, &job));
                CHECK(job.length == mw_sessions[s].body_len && std::memcmp(job.data, mw_sessions[s].body, job.length) == 0);
                CHECK(job.principal == mw_principal);
                CHECK(b.a.finish_manifest(0, job, st.status));
                CHECK_EQ(b.take(), st.reply);
            }
        }
    }
}

static void fixture_frame_rejections(const comm_mapping_t *m) {
    const MwSession &base = mw_sessions[0];
    for (int i = 0; i < MW_FRAME_COUNT; i++) {
        const MwFrame &f = mw_frames[i];
        Bench b(m);
        if (f.session_open) CHECK_EQ(b.send("begin", begin_for(base, 7, 5)), "v1;7;begin;ok");
        bool accepted = false;
        CHECK_EQ(b.send(f.topic, f.payload, false, 0, &accepted), f.reply);
        CHECK(accepted);
        ManifestJob job;
        CHECK(!b.a.claim_manifest(0, &job));                      // nothing was committed by a rejected frame
    }
}

// Default deny: without an authority, or without the named prefix, the management topics do not exist.
static void production_default_is_silent(const comm_mapping_t *m) {
    Bench off(m, 0, /*install=*/false);
    bool accepted = true;
    CHECK_EQ(off.send("begin", begin_for(mw_sessions[0], 7, 5), false, 0, &accepted), "");
    CHECK(!accepted);
    ManifestJob job;
    CHECK(!off.a.claim_manifest(0, &job));
    CHECK(off.auth.principal_calls == 0);                        // not even asked: nothing is subscribed or interpreted

    CommunicationAdapter no_prefix;                              // authority but no named prefix: refused at start
    Authority au; au.principal = 1;
    ManifestAuthority h{principal_of, authorize, &au};
    CHECK(no_prefix.set_manifest_authority(&h) == COMM_OK);
    gmr_t *reg = fx_registry(m);
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, reg};
    CHECK(no_prefix.start(c, 0) == COMM_ERR_SETTING && !no_prefix.running());

    CommunicationAdapter rtu;                                    // RTU without a mailbox base has no management ingress (the mailbox is rtu_mailbox_cases.cpp)
    CHECK(rtu.set_manifest_authority(&h) == COMM_OK);
    comm_config_t rc = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, fx_registry(m)};
    CHECK(rtu.start(rc, 0) == COMM_ERR_SETTING && !rtu.running());

    CommunicationAdapter bad_hooks;                              // an incomplete authority is never installed
    ManifestAuthority no_principal{nullptr, authorize, &au}, no_authorize{principal_of, nullptr, &au};
    CHECK(bad_hooks.set_manifest_authority(&no_principal) == COMM_ERR_SETTING);
    CHECK(bad_hooks.set_manifest_authority(&no_authorize) == COMM_ERR_SETTING);
    CHECK(bad_hooks.set_manifest_authority(nullptr) == COMM_OK);  // null clears
}

static void authentication_is_injected_and_per_message(const comm_mapping_t *m) {
    Bench b(m);
    b.auth.principal = 0;                                         // unauthenticated ingress: refused before any state
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;0;begin;err;unauthorized");
    b.auth.principal = mw_principal;
    b.auth.denied = mw_principal;                                 // authenticated but not permitted
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;err;unauthorized");
    b.auth.denied = 0;
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    b.auth.principal = mw_principal + 1;                          // another principal cannot continue this session
    CHECK_EQ(b.send("chunk", "v1;7;0;00"), "v1;7;chunk;err;unauthorized");
    b.auth.principal = mw_principal;
    CHECK_EQ(b.send("abort", "v1;7"), "v1;7;abort;ok");
}

static void retained_and_disconnected_requests_are_not_input(const comm_mapping_t *m) {
    Bench b(m);
    bool accepted = true;
    const comm_diagnostics_t before = b.a.diagnostics(0);
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5), /*retained=*/true, 0, &accepted), "");
    CHECK(!accepted);
    CHECK(b.a.diagnostics(0).mqtt_retained_ignored == before.mqtt_retained_ignored + 1);
    CHECK_EQ(b.send("chunk", "v1;7;0;00"), "v1;7;chunk;err;no_session");   // the retained begin opened nothing

    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    b.a.on_mqtt_connection(1, false);                             // the broker session is gone
    CHECK_EQ(b.send("chunk", "v1;7;0;00", false, 2, &accepted), "");
    CHECK(!accepted);
    b.a.on_mqtt_connection(3, true);
    CHECK_EQ(b.send("chunk", "v1;7;0;00", false, 3), "v1;7;chunk;err;no_session");   // a new session never continues the old one
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 8, 5), false, 4), "v1;8;begin;ok");
}

static void reply_topic_is_never_a_request(const comm_mapping_t *m) {
    Bench b(m);
    bool accepted = true;
    const std::string payload = begin_for(mw_sessions[0], 7, 5);
    CHECK(!b.a.on_mqtt_message(0, (kRoot + "reply").c_str(), reinterpret_cast<const uint8_t *>(payload.data()), payload.size(), false));
    CHECK_EQ(b.take(), "");
    CHECK_EQ(b.send("chunk", "v1;7;0;00"), "v1;7;chunk;err;no_session");
    CHECK_EQ(b.send("Begin", payload, false, 0, &accepted), "");   // case sensitive; only the four steps are ours
    CHECK(!accepted);
    CHECK(!b.a.on_mqtt_message(0, (std::string(kPrefix) + "/_mgmt/manifest").c_str(), reinterpret_cast<const uint8_t *>("v1;7"), 4, false));
    CHECK(!b.a.on_mqtt_message(0, (kRoot + "begin/extra").c_str(), reinterpret_cast<const uint8_t *>("v1;7"), 4, false));
}

// ACK only after the owner confirms durable activation, bound to the live principal/session/connection.
static void applied_only_after_the_owner_confirms(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    CHECK_EQ(b.take(), "");                                       // committed is not applied
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 8, 6)), "v1;8;begin;err;busy");   // no input while the owner activates
    CHECK_EQ(b.send("abort", "v1;7"), "v1;7;abort;err;busy");
    CHECK(b.a.finish_manifest(0, job, 0));
    CHECK_EQ(b.take(), "v1;7;applied;ok");
    CHECK_EQ(b.take(), "");                                       // consume once
    CHECK(!b.a.finish_manifest(0, job, 0));                       // a stale job cannot finish twice
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 9, 5)), "v1;9;begin;err;stale");  // the floor advanced to 5
}

static void failed_activation_is_reported_and_does_not_advance_the_floor(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK(b.a.finish_manifest(0, job, -1));
    CHECK_EQ(b.take(), "v1;7;applied;err;apply_failed");
    deliver(b, 8, 5);                                             // same revision again: the floor did not move
}

static void disconnect_during_apply_is_recorded_but_never_acknowledged(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    b.a.on_mqtt_connection(1, false);
    b.a.on_mqtt_connection(2, true);
    CHECK(b.a.finish_manifest(2, job, 0));
    CHECK_EQ(b.take(), "");                                       // the new broker session never sees the old session's ack
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 9, 5), false, 3), "v1;9;begin;err;stale");   // but the activation counts
}

// A FAILED activation is not suppressed by the revoke path, so it proves the connection fence on its own.
static void a_failed_activation_is_not_reported_into_another_connection(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    b.a.on_mqtt_connection(1, false);
    CHECK(b.a.finish_manifest(1, job, -1));                       // still disconnected: nothing to publish into
    CHECK_EQ(b.take(), "");

    Bench c(m);
    deliver(c, 7, 5);
    CHECK(c.a.claim_manifest(0, &job));
    c.a.on_mqtt_connection(1, false);
    c.a.on_mqtt_connection(2, true);                              // reconnected: a NEW broker session
    CHECK(c.a.finish_manifest(2, job, -1));
    CHECK_EQ(c.take(), "");
    CHECK(!c.a.finish_manifest(2, job, -1));                      // and the claim is spent
}

// stop() while the owner is activating: the activation is recorded, nobody is told, restart is refused until it ends.
static void stop_during_apply_is_fenced(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    CHECK(b.a.stop(1));
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, b.reg};
    CHECK(b.a.start(c, 2) == COMM_ERR_SETTING && !b.a.running());   // never reconfigure under an open activation
    CHECK(b.a.finish_manifest(2, job, 0));
    CHECK_EQ(b.take(), "");
    CHECK(b.a.start(c, 3) == COMM_OK);
    b.a.on_mqtt_connection(3, true);
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 9, 5), false, 3), "v1;9;begin;err;stale");   // the activation counted
    ManifestJob none;
    CHECK(!b.a.claim_manifest(3, &none));
}

static void stop_drops_an_unread_reply(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.a.on_mqtt_message(0, (kRoot + "begin").c_str(), reinterpret_cast<const uint8_t *>("v1;7;5;4;00000000"), 17, false));
    CHECK(b.a.stop(1));
    CHECK_EQ(b.take(), "");
}

static void finish_while_disconnected_publishes_nothing(const comm_mapping_t *m) {
    Bench b(m);
    deliver(b, 7, 5);
    ManifestJob job;
    CHECK(b.a.claim_manifest(0, &job));
    b.a.on_mqtt_connection(1, false);
    CHECK(b.a.finish_manifest(1, job, 0));
    CHECK_EQ(b.take(), "");
}

static void a_reply_never_crosses_a_connection_change(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.a.on_mqtt_message(0, (kRoot + "begin").c_str(), reinterpret_cast<const uint8_t *>("v1;7;5;4;00000000"), 17, false));
    b.a.on_mqtt_connection(1, false);
    b.a.on_mqtt_connection(2, true);
    CHECK_EQ(b.take(), "");
}

static void claim_needs_a_committed_manifest_and_a_live_authority(const comm_mapping_t *m) {
    Bench b(m);
    ManifestJob job;
    CHECK(!b.a.claim_manifest(0, &job));                          // nothing staged
    CHECK(!b.a.claim_manifest(0, nullptr));
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    CHECK(!b.a.claim_manifest(0, &job));                          // staging, not committed
    CHECK(b.a.set_manifest_active_revision(5));
    CHECK(!b.a.set_manifest_active_revision(4));
}

static void a_stopped_adapter_forgets_every_session(const comm_mapping_t *m) {
    Bench b(m);
    CHECK_EQ(b.send("begin", begin_for(mw_sessions[0], 7, 5)), "v1;7;begin;ok");
    CHECK(b.a.stop(1));
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, b.reg};
    CHECK(b.a.start(c, 2) == COMM_OK);
    b.a.on_mqtt_connection(2, true);
    CHECK_EQ(b.send("chunk", "v1;7;0;00", false, 2), "v1;7;chunk;err;no_session");
}

int run_manifest_ingress_cases(const comm_mapping_t *m) {
    bad = 0;
    fixture_sessions(m);
    fixture_frame_rejections(m);
    production_default_is_silent(m);
    authentication_is_injected_and_per_message(m);
    retained_and_disconnected_requests_are_not_input(m);
    reply_topic_is_never_a_request(m);
    applied_only_after_the_owner_confirms(m);
    failed_activation_is_reported_and_does_not_advance_the_floor(m);
    disconnect_during_apply_is_recorded_but_never_acknowledged(m);
    a_failed_activation_is_not_reported_into_another_connection(m);
    stop_during_apply_is_fenced(m);
    stop_drops_an_unread_reply(m);
    finish_while_disconnected_publishes_nothing(m);
    a_reply_never_crosses_a_connection_change(m);
    claim_needs_a_committed_manifest_and_a_live_authority(m);
    a_stopped_adapter_forgets_every_session(m);
    return bad;
}
