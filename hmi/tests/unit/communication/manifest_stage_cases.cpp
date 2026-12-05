// Staged manifest delivery state machine (#71): transport-independent, disabled by default, fail closed.
// CRC is integrity only; every step asks the injected authorization hook with the transport principal that began the
// session, and the manifest is applied by the configuration owner between claim_apply() and finish_apply(), never from
// the transport input path and never while the state machine is called.
#include <cstdio>
#include <cstring>

#include "communication_manifest_stage.h"
#include "communication_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL manifest_stage_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using namespace smarthome;
using R = StageResult;

namespace {
uint64_t rv_ = 0;
const uint32_t P = 11;          // the transport principal / connection generation that owns the session
struct Ctx {
    bool allow = true;
    int deny_op = -1;                 // deny only this StageOp
    uint32_t deny_principal = 0;      // deny every op of this principal
    uint32_t last_principal = 0;
    int auth_calls = 0;
    int apply_calls = 0;
    int apply_status = 0;             // 0 = success
    uint8_t got[COMM_MANIFEST_MAX_BYTES] = {};
    size_t got_len = 0;
    uint64_t got_revision = 0;
};
bool authorize(void *c, StageOp op, uint32_t principal) {
    Ctx *x = static_cast<Ctx *>(c);
    x->auth_calls++;
    x->last_principal = principal;
    return x->allow && x->deny_op != static_cast<int>(op) && x->deny_principal != principal;
}

struct Rig {
    Ctx ctx;
    ManifestStaging s;
    uint8_t payload[100];
    uint32_t crc = 0;
    Rig() {
        for (size_t i = 0; i < sizeof payload; i++) payload[i] = static_cast<uint8_t>(i * 7 + 3);
        crc = manifest_crc32(payload, sizeof payload);
        s.configure(true, StageHooks{authorize, &ctx}, StageLimits{});
    }
    R begin(uint64_t now, uint32_t id = 1, uint64_t rev = 5, size_t total = 100, uint32_t who = P) { return s.begin(now, who, id, rev, total, crc); }
    R chunk(uint64_t now, size_t off, size_t len, uint32_t id = 1, uint32_t who = P) { return s.chunk(now, who, id, off, payload + off, len); }
    R commit(uint64_t now, uint32_t id = 1, uint32_t who = P) { return s.commit(now, who, id); }
    // The configuration owner: claim under the owner's serialization, apply OUTSIDE the state machine, then finish.
    R apply_now(uint64_t now) {
        StageJob job;
        R r = s.claim_apply(now, &job);
        if (r != R::OK) return r;
        ctx.apply_calls++;
        ctx.got_len = job.length;
        ctx.got_revision = job.revision;
        if (job.length <= sizeof ctx.got) std::memcpy(ctx.got, job.data, job.length);
        return s.finish_apply(job, ctx.apply_status);
    }
    void deliver(uint64_t now = 0) {
        CHECK(begin(now) == R::OK);
        CHECK(chunk(now, 0, 24) == R::OK);
        CHECK(chunk(now, 24, 24) == R::OK);
        CHECK(chunk(now, 48, 24) == R::OK);
        CHECK(chunk(now, 72, 24) == R::OK);
        CHECK(chunk(now, 96, 4) == R::OK);
    }
};
}  // namespace

static void crc_vector() {
    const char *v = "123456789";
    CHECK(manifest_crc32(reinterpret_cast<const uint8_t *>(v), 9) == 0xCBF43926u);
    CHECK(manifest_crc32(nullptr, 0) == 0u);
}

static void disabled_by_default_and_fail_closed() {
    ManifestStaging s;                                       // never configured
    uint8_t b[4] = {1, 2, 3, 4};
    CHECK(s.begin(0, P, 1, 1, 4, 0) == R::DISABLED);
    CHECK(s.chunk(0, P, 1, 0, b, 4) == R::DISABLED);
    CHECK(s.commit(0, P, 1) == R::DISABLED);
    CHECK(s.abort(P, 1) == R::DISABLED);
    StageJob job0;
    CHECK(s.claim_apply(0, &job0) == R::DISABLED);
    CHECK(s.state() == StageState::IDLE);
    Ctx c;
    s.configure(false, StageHooks{authorize, &c}, StageLimits{});   // explicit off
    CHECK(s.begin(0, P, 1, 1, 4, 0) == R::DISABLED);
    CHECK(c.auth_calls == 0 && c.apply_calls == 0);
    s.configure(true, StageHooks{nullptr, &c}, StageLimits{});   // enabled without authorization
    CHECK(s.begin(0, P, 1, 1, 4, 0) == R::DISABLED);
    CHECK(c.apply_calls == 0);
}

static void happy_path_acks_only_after_apply() {
    Rig r;
    r.deliver();
    CHECK(r.s.state() == StageState::STAGING);
    CHECK(r.commit(1, 1) == R::OK);
    CHECK(r.s.state() == StageState::READY);
    CHECK(r.ctx.apply_calls == 0);                           // commit alone never applies
    CHECK(!r.s.take_ack(P, 1, &rv_));
    CHECK(r.apply_now(2) == R::OK);
    CHECK(r.ctx.apply_calls == 1);
    CHECK(r.ctx.got_len == 100 && r.ctx.got_revision == 5);
    CHECK(std::memcmp(r.ctx.got, r.payload, 100) == 0);
    CHECK(r.s.take_ack(P, 1, &rv_) && rv_ == 5);
    CHECK(!r.s.take_ack(P, 1, &rv_));                        // consume once: the same result is never reported twice
    CHECK(!r.s.take_ack(P, 2, &rv_));
    CHECK(r.s.active_revision() == 5);
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.apply_now(3) == R::NOT_READY);                 // never applied twice
    CHECK(r.ctx.apply_calls == 1);
}

static void authorization_every_step() {
    for (int op = 0; op < 5; op++) {
        Rig r;
        r.ctx.deny_op = op;
        R begin = r.begin(0);
        if (op == static_cast<int>(StageOp::BEGIN)) { CHECK(begin == R::UNAUTHORIZED); CHECK(r.s.state() == StageState::IDLE); continue; }
        CHECK(begin == R::OK);
        R c = r.chunk(0, 0, 24);
        if (op == static_cast<int>(StageOp::CHUNK)) { CHECK(c == R::UNAUTHORIZED); CHECK(r.s.received() == 0); continue; }
        CHECK(c == R::OK);
        for (size_t off = 24; off < 100; off += 24) CHECK(r.chunk(0, off, off + 24 <= 100 ? 24 : 100 - off) == R::OK);
        R cm = r.commit(0, 1);
        if (op == static_cast<int>(StageOp::COMMIT)) { CHECK(cm == R::UNAUTHORIZED); CHECK(r.s.state() == StageState::STAGING); continue; }
        CHECK(cm == R::OK);
        R ap = r.apply_now(0);
        if (op == static_cast<int>(StageOp::APPLY)) { CHECK(ap == R::UNAUTHORIZED); CHECK(r.ctx.apply_calls == 0); CHECK(!r.s.take_ack(P, 1, &rv_)); continue; }
        CHECK(op == static_cast<int>(StageOp::ABORT));       // abort is the only step that is not exercised above
        CHECK(ap == R::OK);
    }
    Rig r;
    r.ctx.allow = false;
    CHECK(r.begin(0) == R::UNAUTHORIZED);
    CHECK(r.ctx.apply_calls == 0);
}

static void abort_needs_authorization_too() {
    Rig r;
    CHECK(r.begin(0) == R::OK);
    r.ctx.deny_op = static_cast<int>(StageOp::ABORT);
    CHECK(r.s.abort(P, 1) == R::UNAUTHORIZED);
    CHECK(r.s.state() == StageState::STAGING);
    r.ctx.deny_op = -1;
    CHECK(r.s.abort(P, 1) == R::OK);
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.s.abort(P, 1) == R::NO_SESSION);
}

static void begin_validation() {
    Rig r;
    CHECK(r.begin(0, 0) == R::BAD_REQUEST);                  // session id 0
    CHECK(r.begin(0, 1, 0) == R::BAD_REQUEST);               // revision 0
    CHECK(r.begin(0, 1, 5, 0) == R::BAD_REQUEST);            // empty manifest
    CHECK(r.begin(0, 1, 5, COMM_MANIFEST_MAX_BYTES + 1) == R::RANGE);
    CHECK(r.s.state() == StageState::IDLE);
    Rig m;                                                   // exactly the maximum is accepted
    CHECK(m.s.begin(0, P, 1, 5, COMM_MANIFEST_MAX_BYTES, 0) == R::OK);
}

static void revision_must_advance() {
    Rig r;
    r.s.set_active_revision(5);
    CHECK(r.begin(0, 1, 5) == R::STALE_REVISION);            // equal is stale
    CHECK(r.begin(0, 1, 4) == R::STALE_REVISION);
    CHECK(r.begin(0, 1, 6) == R::OK);
    Rig a;
    a.deliver();
    CHECK(a.commit(0, 1) == R::OK);
    CHECK(a.apply_now(0) == R::OK);
    CHECK(a.begin(1, 2, 5) == R::STALE_REVISION);            // the applied revision is now the floor
    CHECK(a.begin(1, 2, 6) == R::OK);
}

static void one_session_at_a_time() {
    Rig r;
    CHECK(r.begin(0, 1) == R::OK);
    CHECK(r.begin(1, 2) == R::BUSY);
    CHECK(r.begin(1, 1) == R::BUSY);                         // even the same id cannot restart a session
    CHECK(r.chunk(1, 0, 24, 2) == R::WRONG_SESSION);
    CHECK(r.commit(1, 2) == R::WRONG_SESSION);
    CHECK(r.s.abort(P, 2) == R::WRONG_SESSION);
    CHECK(r.s.state() == StageState::STAGING);
    CHECK(r.s.abort(P, 1) == R::OK);
    CHECK(r.begin(2, 2) == R::OK);
}

static void chunk_rules() {
    Rig r;
    CHECK(r.chunk(0, 0, 24) == R::NO_SESSION);
    CHECK(r.begin(0) == R::OK);
    CHECK(r.s.chunk(0, P, 1, 0, r.payload, 0) == R::BAD_REQUEST);          // empty chunk
    CHECK(r.s.chunk(0, P, 1, 0, nullptr, 4) == R::BAD_REQUEST);
    CHECK(r.chunk(0, 0, COMM_MANIFEST_MAX_CHUNK + 1) == R::RANGE);
    CHECK(r.chunk(0, 24, 24) == R::GAP);                                // first chunk must start at 0
    CHECK(r.chunk(0, 0, 24) == R::OK);
    CHECK(r.chunk(0, 48, 24) == R::GAP);                                // hole
    CHECK(r.s.received() == 24);
    CHECK(r.chunk(0, 20, 24) == R::OVERLAP);                            // starts inside, extends beyond
    CHECK(r.s.received() == 24);
    CHECK(r.chunk(0, 0, 24) == R::OK);                                  // identical re-delivery is idempotent
    CHECK(r.chunk(0, 8, 8) == R::OK);                                   // identical sub-range of received data
    CHECK(r.s.received() == 24);
    uint8_t other[24];
    std::memcpy(other, r.payload, 24);
    other[23] ^= 1;
    CHECK(r.s.chunk(0, P, 1, 0, other, 24) == R::CONFLICT);               // same range, different bytes
    CHECK(r.s.received() == 24);
    CHECK(r.chunk(0, 24, 24) == R::OK);                                 // delivery continues after the rejections
    CHECK(r.s.chunk(0, P, 1, 60, r.payload + 60, 24) == R::GAP);
    CHECK(r.chunk(0, 48, 24) == R::OK);
    CHECK(r.chunk(0, 72, 24) == R::OK);
    CHECK(r.s.chunk(0, P, 1, 96, r.payload + 96, 5) == R::RANGE);          // past the declared total
    CHECK(r.chunk(0, 96, 4) == R::OK);
    CHECK(r.s.received() == 100);
    CHECK(r.s.chunk(0, P, 1, 100, r.payload, 1) == R::RANGE);              // nothing after the end
}

static void commit_rules() {
    Rig r;
    CHECK(r.commit(0, 1) == R::NO_SESSION);
    CHECK(r.begin(0) == R::OK);
    CHECK(r.chunk(0, 0, 24) == R::OK);
    CHECK(r.commit(0, 1) == R::INCOMPLETE);
    CHECK(r.s.state() == StageState::STAGING);               // still open: the sender may finish
    Rig c;
    c.crc ^= 1;                                              // CRC mismatch ends the session
    c.deliver();
    CHECK(c.commit(0, 1) == R::CRC);
    CHECK(c.s.state() == StageState::IDLE);
    CHECK(c.ctx.apply_calls == 0);
    CHECK(c.apply_now(0) == R::NOT_READY);
    Rig d;
    d.deliver();
    CHECK(d.commit(0, 1) == R::OK);
    CHECK(d.commit(0, 1) == R::BAD_REQUEST);               // committed already: the next step is apply
    CHECK(d.chunk(0, 0, 24) == R::BAD_REQUEST);
    CHECK(d.begin(0, 2, 9) == R::BUSY);                      // ready but unapplied manifest blocks a new session
}

static void apply_failure_keeps_revision() {
    Rig r;
    r.ctx.apply_status = 7;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    CHECK(r.apply_now(0) == R::APPLY_FAILED);
    CHECK(r.ctx.apply_calls == 1);
    CHECK(!r.s.take_ack(P, 1, &rv_));
    CHECK(r.s.active_revision() == 0);
    CHECK(r.s.state() == StageState::IDLE);
    r.ctx.apply_status = 0;
    r.deliver();                                             // same revision may be retried in a new session
    r.s.abort(P, 1);
    CHECK(r.begin(1, 2, 5) == R::OK);
}

static void timeout_boundaries() {
    Rig r;                                                   // default limit
    const uint64_t t = StageLimits{}.timeout_ms;
    CHECK(r.begin(1000) == R::OK);
    CHECK(r.chunk(1000 + t, 0, 24) == R::OK);                // exactly at the limit is still alive and refreshes it
    CHECK(r.chunk(1000 + t + t, 24, 24) == R::OK);
    CHECK(r.chunk(1000 + 2 * t + t + 1, 48, 24) == R::TIMEOUT);
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.begin(1000 + 4 * t, 2) == R::OK);                // a new session may start after expiry
    Rig k;
    CHECK(k.begin(0) == R::OK);
    k.s.tick(t);
    CHECK(k.s.state() == StageState::STAGING);
    k.s.tick(t + 1);
    CHECK(k.s.state() == StageState::IDLE);
    CHECK(k.commit(t + 2, 1) == R::NO_SESSION);
    Rig q;                                                   // a ready manifest also expires if never applied
    q.deliver();
    CHECK(q.commit(10, 1) == R::OK);
    q.s.tick(10 + t + 1);
    CHECK(q.s.state() == StageState::IDLE);
    CHECK(q.apply_now(10 + t + 2) == R::NOT_READY);
    CHECK(q.ctx.apply_calls == 0);
}

static void clock_going_backwards_is_safe() {
    Rig r;
    CHECK(r.begin(5000) == R::OK);
    CHECK(r.chunk(100, 0, 24) == R::OK);                     // earlier clock value: no underflow, no false expiry
    r.s.tick(50);
    CHECK(r.s.state() == StageState::STAGING);
}

static void ack_is_bound_to_principal_session_and_revision() {
    Rig r;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    CHECK(r.apply_now(0) == R::OK);
    CHECK(!r.s.take_ack(P + 1, 1, &rv_));                    // another principal cannot read the result
    CHECK(!r.s.take_ack(P, 2, &rv_));                        // nor another session
    CHECK(r.s.take_ack(P, 1, &rv_) && rv_ == 5);
    // A restarted or failed session that reuses the same session id must never see an old success.
    Rig o;
    o.deliver();
    CHECK(o.commit(0, 1) == R::OK);
    CHECK(o.apply_now(0) == R::OK);                          // success is pending, not yet consumed
    CHECK(o.begin(1, 1, 6) == R::OK);                        // same id, new revision: begins a new session
    CHECK(!o.s.take_ack(P, 1, &rv_));                        // the old success is gone
    o.s.abort(P, 1);
    CHECK(!o.s.take_ack(P, 1, &rv_));
    Rig f;                                                   // success, then a failed session with the same id
    f.deliver();
    CHECK(f.commit(0, 1) == R::OK);
    CHECK(f.apply_now(0) == R::OK);
    f.ctx.apply_status = 3;
    CHECK(f.begin(1, 1, 6) == R::OK);
    for (size_t off = 0; off < 100; off += 24) CHECK(f.chunk(1, off, off + 24 <= 100 ? 24 : 100 - off) == R::OK);
    CHECK(f.commit(1, 1) == R::OK);
    CHECK(f.apply_now(1) == R::APPLY_FAILED);
    CHECK(!f.s.take_ack(P, 1, &rv_));
    Rig c;                                                   // reconfigure clears a pending result
    c.deliver();
    CHECK(c.commit(0, 1) == R::OK);
    CHECK(c.apply_now(0) == R::OK);
    c.s.configure(true, StageHooks{authorize, &c.ctx}, StageLimits{});
    CHECK(!c.s.take_ack(P, 1, &rv_));
    Rig v;                                                   // revocation clears it as well
    v.deliver();
    CHECK(v.commit(0, 1) == R::OK);
    CHECK(v.apply_now(0) == R::OK);
    v.s.revoke(P);
    CHECK(!v.s.take_ack(P, 1, &rv_));
}

static void principal_must_stay_the_same() {
    Rig r;
    CHECK(r.begin(0) == R::OK);
    CHECK(r.ctx.last_principal == P);
    CHECK(r.chunk(0, 0, 24, 1, P + 1) == R::UNAUTHORIZED);   // another connection cannot feed the session
    CHECK(r.s.received() == 0);
    CHECK(r.commit(0, 1, P + 1) == R::UNAUTHORIZED);
    CHECK(r.s.abort(P + 1, 1) == R::UNAUTHORIZED);
    CHECK(r.s.state() == StageState::STAGING);
    CHECK(r.begin(0, 2, 6, 100, 0) == R::BAD_REQUEST);       // principal 0 is not a principal
    for (size_t off = 0; off < 100; off += 24) CHECK(r.chunk(0, off, off + 24 <= 100 ? 24 : 100 - off) == R::OK);
    CHECK(r.commit(0, 1) == R::OK);
    r.ctx.deny_principal = P;                                // authorization revoked before apply
    CHECK(r.apply_now(0) == R::UNAUTHORIZED);
    CHECK(r.ctx.apply_calls == 0);
    CHECK(r.ctx.last_principal == P);                        // apply is authorized as the principal that began it
    r.ctx.deny_principal = 0;
    CHECK(r.apply_now(0) == R::OK);
}

static void revoke_drops_only_that_principal() {
    Rig r;
    CHECK(r.begin(0) == R::OK);
    r.s.revoke(P + 1);
    CHECK(r.s.state() == StageState::STAGING);
    r.s.revoke(P);
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.chunk(0, 0, 24) == R::NO_SESSION);
}

static void revision_floor_is_rechecked_before_apply() {
    Rig r;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    CHECK(r.s.set_active_revision(5));                       // the floor reaches the staged revision after begin
    CHECK(r.apply_now(0) == R::STALE_REVISION);
    CHECK(r.ctx.apply_calls == 0);
    CHECK(r.s.state() == StageState::IDLE);
    Rig n;
    n.deliver();
    CHECK(n.commit(0, 1) == R::OK);
    CHECK(n.s.set_active_revision(4));                       // below the staged revision: still fine
    CHECK(n.apply_now(0) == R::OK);
}

static void revision_floor_never_goes_backwards() {
    Rig r;
    CHECK(r.s.set_active_revision(9));
    CHECK(!r.s.set_active_revision(8));
    CHECK(r.s.active_revision() == 9);
    CHECK(r.s.set_active_revision(9));                       // equal is accepted and changes nothing
    CHECK(r.begin(0, 1, 9) == R::STALE_REVISION);
}

static void apply_ownership_handoff() {
    Rig r;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    StageJob job;
    CHECK(r.s.claim_apply(0, &job) == R::OK);
    CHECK(r.s.state() == StageState::APPLYING);
    CHECK(job.length == 100 && job.revision == 5 && job.session == 1 && job.principal == P);
    CHECK(std::memcmp(job.data, r.payload, 100) == 0);
    // While the owner applies outside the machine: no transport input can touch the buffer or the state.
    CHECK(r.begin(0, 2, 6) == R::BUSY);
    CHECK(r.chunk(0, 0, 24) == R::BUSY);
    CHECK(r.commit(0, 1) == R::BUSY);
    CHECK(r.s.abort(P, 1) == R::BUSY);
    r.s.tick(1000000);                                       // no expiry while an apply is in flight
    CHECK(r.s.state() == StageState::APPLYING);
    StageJob second;
    CHECK(r.s.claim_apply(0, &second) == R::NOT_READY);      // one owner call at a time
    r.s.configure(false, StageHooks{authorize, &r.ctx}, StageLimits{});
    CHECK(r.s.state() == StageState::APPLYING);              // reconfigure is refused while applying
    CHECK(std::memcmp(job.data, r.payload, 100) == 0);       // the buffer is still intact
    StageJob forged = job;
    forged.session = 7;
    CHECK(r.s.finish_apply(forged, 0) == R::WRONG_SESSION);
    CHECK(r.s.state() == StageState::APPLYING);
    CHECK(r.s.finish_apply(job, 0) == R::OK);
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.s.take_ack(P, 1, &rv_) && rv_ == 5);
    CHECK(r.s.finish_apply(job, 0) == R::NOT_READY);         // a job finishes once
}

static void stale_job_cannot_finish_a_later_claim() {
    Rig r;
    r.ctx.apply_status = 9;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    StageJob old_job;
    CHECK(r.s.claim_apply(0, &old_job) == R::OK);
    CHECK(r.s.finish_apply(old_job, 9) == R::APPLY_FAILED);   // floor unchanged: the same revision can be retried
    r.deliver(1);                                             // same session id, same revision, same principal
    CHECK(r.commit(1, 1) == R::OK);
    StageJob fresh;
    CHECK(r.s.claim_apply(1, &fresh) == R::OK);
    CHECK(fresh.token != old_job.token);
    CHECK(r.s.finish_apply(old_job, 0) == R::NOT_READY);      // the stale job must not complete the new claim
    CHECK(r.s.state() == StageState::APPLYING);
    CHECK(!r.s.take_ack(P, 1, &rv_));
    CHECK(r.s.finish_apply(fresh, 0) == R::OK);
}

static void revoke_during_apply_withholds_the_ack() {
    Rig r;
    r.deliver();
    CHECK(r.commit(0, 1) == R::OK);
    StageJob job;
    CHECK(r.s.claim_apply(0, &job) == R::OK);
    r.s.revoke(P);                                           // the owner may already have activated; nobody is told "ok"
    CHECK(r.s.finish_apply(job, 0) == R::UNAUTHORIZED);
    CHECK(!r.s.take_ack(P, 1, &rv_));
    CHECK(r.s.state() == StageState::IDLE);
    CHECK(r.s.active_revision() == 5);                       // an activated manifest still moves the floor
}

int run_manifest_stage_cases(const comm_mapping_t *) {
    bad = 0;
    crc_vector();
    disabled_by_default_and_fail_closed();
    happy_path_acks_only_after_apply();
    authorization_every_step();
    abort_needs_authorization_too();
    begin_validation();
    revision_must_advance();
    one_session_at_a_time();
    chunk_rules();
    commit_rules();
    apply_failure_keeps_revision();
    timeout_boundaries();
    clock_going_backwards_is_safe();
    ack_is_bound_to_principal_session_and_revision();
    principal_must_stay_the_same();
    revoke_drops_only_that_principal();
    revision_floor_is_rechecked_before_apply();
    revision_floor_never_goes_backwards();
    apply_ownership_handoff();
    stale_job_cannot_finish_a_later_claim();
    revoke_during_apply_withholds_the_ack();
    return bad;
}
