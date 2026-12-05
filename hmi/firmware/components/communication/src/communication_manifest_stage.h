#ifndef SMARTHOME_COMMUNICATION_MANIFEST_STAGE_H
#define SMARTHOME_COMMUNICATION_MANIFEST_STAGE_H
// Staged manifest delivery state machine (#71). PRIVATE to the communication component: it is not wired to any
// transport, adds no topic, and is not public API until the owner agrees the exact bounded format and API.
//
// Transport independent and disabled by default (fail closed). It only accumulates and verifies bytes:
//   * one staging session at a time, an idle timeout, an explicit abort and revoke;
//   * every call carries the transport PRINCIPAL (an opaque nonzero id of the authenticated connection/session
//     generation, supplied by the transport owner). The principal that began a session must be the one that feeds,
//     commits, aborts and applies it, and the injected authorization hook is asked for every step with it. This class
//     cannot authenticate anybody: until the transport owner can enforce a principal, keep provisioning disabled;
//   * chunks must arrive in order: a gap, a partial overlap or a conflicting duplicate is rejected, an identical
//     re-delivery of bytes already received is accepted without effect;
//   * commit verifies completeness and the CRC-32 (INTEGRITY ONLY, it is not authentication);
//   * the revision must be strictly newer than the active floor at begin AND again immediately before the apply
//     is claimed; the floor never moves backwards.
// Applying is a three-step handoff owned by the serialized configuration owner, never the transport path:
//   claim_apply()  (inside the owner's serialization) re-checks revision and authorization and moves to APPLYING;
//   the owner activates the manifest from job.data OUTSIDE this class (no transport lock, no GUI thread);
//   finish_apply() (inside the serialization again) records the outcome.
// While APPLYING the buffer is never written, dropped or expired and every transport call answers BUSY; configure()
// is refused. job.data stays valid from a successful claim_apply() until finish_apply() returns. The result of a
// successful apply is a consume-once ACK bound to (principal, session, revision): take_ack(). It is cleared by a new
// accepted begin, by configure() and by revoke(), and is never reported twice.
// The input is schema/instance configuration bytes only; this class never sees a ledger or a permission.
// Not thread safe: the owner serializes all calls. No allocation.
#include <stddef.h>
#include <stdint.h>

enum {
    COMM_MANIFEST_MAX_BYTES = 2048,   // largest manifest; a larger one is refused at begin
    COMM_MANIFEST_MAX_CHUNK = 24      // largest chunk, equal to the MQTT directory text chunk
};

namespace smarthome {

enum class StageOp { BEGIN = 0, CHUNK, COMMIT, ABORT, APPLY };
enum class StageState { IDLE, STAGING, READY, APPLYING };
enum class StageResult {
    OK,
    DISABLED,          // not enabled, or no authorization / apply hook: fail closed
    UNAUTHORIZED,
    BAD_REQUEST,       // malformed argument or a step that does not fit the state
    BUSY,              // another session (or an unapplied manifest) exists
    NO_SESSION,
    WRONG_SESSION,
    RANGE,             // size or offset outside the declared bounds
    GAP,
    OVERLAP,
    CONFLICT,          // same range as received data, different bytes
    INCOMPLETE,
    CRC,
    STALE_REVISION,    // not newer than the active revision
    TIMEOUT,
    NOT_READY,
    APPLY_FAILED
};

struct StageHooks {
    bool (*authorize)(void *ctx, StageOp op, uint32_t principal);   // asked at every step; false = refuse
    void *ctx;
};
// One claimed manifest. Valid from claim_apply() until finish_apply().
struct StageJob {
    const uint8_t *data = nullptr;
    size_t length = 0;
    uint64_t revision = 0;
    uint32_t session = 0, principal = 0, token = 0;
};
struct StageLimits {
    uint32_t timeout_ms = 10000;   // idle time after which a session or an unapplied manifest is dropped
};

uint32_t manifest_crc32(const uint8_t *data, size_t length);   // IEEE 802.3 CRC-32, integrity only

class ManifestStaging {
public:
    ManifestStaging();
    // Default is disabled. Enabling needs the authorization hook; otherwise every operation answers DISABLED.
    // Refused (false) while an apply is in flight. Drops any session and pending ACK.
    bool configure(bool enabled, const StageHooks &hooks, const StageLimits &limits);
    // The floor only moves forward (false and unchanged when lower; equal is accepted).
    bool set_active_revision(uint64_t revision);

    StageResult begin(uint64_t now_ms, uint32_t principal, uint32_t session, uint64_t revision, size_t total, uint32_t crc32);
    StageResult chunk(uint64_t now_ms, uint32_t principal, uint32_t session, size_t offset, const uint8_t *data, size_t length);
    StageResult commit(uint64_t now_ms, uint32_t principal, uint32_t session);
    StageResult abort(uint32_t principal, uint32_t session);
    // The principal's connection or authorization is gone: drops its session and pending ACK. During an apply the
    // outcome is recorded but never acknowledged.
    void revoke(uint32_t principal);
    void tick(uint64_t now_ms);                  // drops an expired session or unapplied manifest; never during an apply

    StageResult claim_apply(uint64_t now_ms, StageJob *job);
    StageResult finish_apply(const StageJob &job, int status);   // status 0 = activated and verified by the owner
    // Consume-once result of a successful apply for exactly this principal and session.
    bool take_ack(uint32_t principal, uint32_t session, uint64_t *revision);

    StageState state() const { return state_; }
    size_t received() const { return received_; }
    uint64_t active_revision() const { return active_revision_; }

private:
    bool usable() const { return enabled_ && hooks_.authorize; }
    bool expired(uint64_t now_ms) const;
    void drop();
    bool allow(StageOp op, uint32_t principal) { return hooks_.authorize(hooks_.ctx, op, principal); }

    bool enabled_ = false;
    StageHooks hooks_{nullptr, nullptr};
    StageLimits limits_;
    StageState state_ = StageState::IDLE;
    uint32_t principal_ = 0, session_ = 0, crc_ = 0, token_ = 0;
    bool revoked_ = false;
    bool ack_valid_ = false;
    uint32_t ack_principal_ = 0, ack_session_ = 0;
    uint64_t ack_revision_ = 0;
    uint64_t revision_ = 0, active_revision_ = 0, touched_ms_ = 0;
    size_t total_ = 0, received_ = 0;
    uint8_t buffer_[COMM_MANIFEST_MAX_BYTES];
};

}  // namespace smarthome
#endif
