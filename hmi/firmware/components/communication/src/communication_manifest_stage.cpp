#include "communication_manifest_stage.h"

#include <string.h>

namespace smarthome {

uint32_t manifest_crc32(const uint8_t *data, size_t length) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; data && i < length; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

ManifestStaging::ManifestStaging() { memset(buffer_, 0, sizeof buffer_); }

bool ManifestStaging::configure(bool enabled, const StageHooks &hooks, const StageLimits &limits) {
    if (state_ == StageState::APPLYING) return false;
    drop();
    ack_valid_ = false;
    enabled_ = enabled;
    hooks_ = hooks;
    limits_ = limits;
    return true;
}

bool ManifestStaging::set_active_revision(uint64_t revision) {
    if (revision < active_revision_) return false;
    active_revision_ = revision;
    return true;
}

void ManifestStaging::drop() {
    state_ = StageState::IDLE;
    principal_ = session_ = 0;
    revoked_ = false;
    total_ = received_ = 0;
    memset(buffer_, 0, sizeof buffer_);
}

bool ManifestStaging::expired(uint64_t now_ms) const {
    // A clock that went backwards never expires anything (no unsigned underflow).
    return (state_ == StageState::STAGING || state_ == StageState::READY) &&
           now_ms > touched_ms_ && now_ms - touched_ms_ > limits_.timeout_ms;
}

void ManifestStaging::tick(uint64_t now_ms) {
    if (expired(now_ms)) drop();
}

StageResult ManifestStaging::begin(uint64_t now_ms, uint32_t principal, uint32_t session, uint64_t revision,
                                   size_t total, uint32_t crc32) {
    if (!usable()) return StageResult::DISABLED;
    if (principal == 0) return StageResult::BAD_REQUEST;
    if (!allow(StageOp::BEGIN, principal)) return StageResult::UNAUTHORIZED;
    tick(now_ms);
    if (state_ != StageState::IDLE) return StageResult::BUSY;       // includes an apply in flight
    if (session == 0 || revision == 0 || total == 0) return StageResult::BAD_REQUEST;
    if (total > COMM_MANIFEST_MAX_BYTES) return StageResult::RANGE;
    if (revision <= active_revision_) return StageResult::STALE_REVISION;
    drop();
    ack_valid_ = false;                                          // an old result never survives a new session
    state_ = StageState::STAGING;
    principal_ = principal;
    session_ = session;
    revision_ = revision;
    total_ = total;
    crc_ = crc32;
    touched_ms_ = now_ms;
    return StageResult::OK;
}

StageResult ManifestStaging::chunk(uint64_t now_ms, uint32_t principal, uint32_t session, size_t offset,
                                   const uint8_t *data, size_t length) {
    if (!usable()) return StageResult::DISABLED;
    if (principal == 0) return StageResult::BAD_REQUEST;
    if (!allow(StageOp::CHUNK, principal)) return StageResult::UNAUTHORIZED;
    if (state_ == StageState::APPLYING) return StageResult::BUSY;
    const bool was_open = state_ != StageState::IDLE;
    tick(now_ms);
    if (state_ == StageState::IDLE) return was_open ? StageResult::TIMEOUT : StageResult::NO_SESSION;
    if (principal != principal_) return StageResult::UNAUTHORIZED;
    if (session != session_) return StageResult::WRONG_SESSION;
    if (state_ != StageState::STAGING) return StageResult::BAD_REQUEST;
    if (!data || length == 0) return StageResult::BAD_REQUEST;
    if (length > COMM_MANIFEST_MAX_CHUNK) return StageResult::RANGE;
    if (offset > total_ || length > total_ - offset) return StageResult::RANGE;
    if (offset > received_) return StageResult::GAP;
    if (offset + length <= received_) {                          // entirely inside what we already hold
        if (memcmp(buffer_ + offset, data, length) != 0) return StageResult::CONFLICT;
        touched_ms_ = now_ms > touched_ms_ ? now_ms : touched_ms_;
        return StageResult::OK;
    }
    if (offset != received_) return StageResult::OVERLAP;       // starts inside, extends beyond
    memcpy(buffer_ + offset, data, length);
    received_ += length;
    touched_ms_ = now_ms > touched_ms_ ? now_ms : touched_ms_;
    return StageResult::OK;
}

StageResult ManifestStaging::commit(uint64_t now_ms, uint32_t principal, uint32_t session) {
    if (!usable()) return StageResult::DISABLED;
    if (principal == 0) return StageResult::BAD_REQUEST;
    if (!allow(StageOp::COMMIT, principal)) return StageResult::UNAUTHORIZED;
    if (state_ == StageState::APPLYING) return StageResult::BUSY;
    tick(now_ms);
    if (state_ == StageState::IDLE) return StageResult::NO_SESSION;
    if (principal != principal_) return StageResult::UNAUTHORIZED;
    if (session != session_) return StageResult::WRONG_SESSION;
    if (state_ != StageState::STAGING) return StageResult::BAD_REQUEST;
    if (received_ != total_) return StageResult::INCOMPLETE;
    if (manifest_crc32(buffer_, total_) != crc_) {
        drop();
        return StageResult::CRC;
    }
    state_ = StageState::READY;
    touched_ms_ = now_ms > touched_ms_ ? now_ms : touched_ms_;
    return StageResult::OK;
}

StageResult ManifestStaging::abort(uint32_t principal, uint32_t session) {
    if (!usable()) return StageResult::DISABLED;
    if (principal == 0) return StageResult::BAD_REQUEST;
    if (!allow(StageOp::ABORT, principal)) return StageResult::UNAUTHORIZED;
    if (state_ == StageState::APPLYING) return StageResult::BUSY;
    if (state_ == StageState::IDLE) return StageResult::NO_SESSION;
    if (principal != principal_) return StageResult::UNAUTHORIZED;
    if (session != session_) return StageResult::WRONG_SESSION;
    drop();
    return StageResult::OK;
}

void ManifestStaging::revoke(uint32_t principal) {
    if (principal == 0) return;
    if (ack_valid_ && ack_principal_ == principal) ack_valid_ = false;
    if (state_ == StageState::IDLE || principal_ != principal) return;
    if (state_ == StageState::APPLYING) revoked_ = true;        // recorded at finish_apply(); the owner may be mid-activation
    else drop();
}

StageResult ManifestStaging::claim_apply(uint64_t now_ms, StageJob *job) {
    if (!usable()) return StageResult::DISABLED;
    if (!job) return StageResult::BAD_REQUEST;
    tick(now_ms);
    if (state_ != StageState::READY) return StageResult::NOT_READY;
    if (revision_ <= active_revision_) {                         // the floor advanced after begin
        drop();
        return StageResult::STALE_REVISION;
    }
    if (!allow(StageOp::APPLY, principal_)) return StageResult::UNAUTHORIZED;
    state_ = StageState::APPLYING;
    token_++;
    job->data = buffer_;
    job->length = total_;
    job->revision = revision_;
    job->session = session_;
    job->principal = principal_;
    job->token = token_;
    return StageResult::OK;
}

StageResult ManifestStaging::finish_apply(const StageJob &job, int status) {
    if (state_ != StageState::APPLYING || job.token != token_) return StageResult::NOT_READY;
    if (job.session != session_ || job.principal != principal_ || job.revision != revision_) return StageResult::WRONG_SESSION;
    const bool revoked = revoked_;
    const uint32_t session = session_, principal = principal_;
    const uint64_t revision = revision_;
    drop();
    if (status != 0) return StageResult::APPLY_FAILED;
    if (revision > active_revision_) active_revision_ = revision;   // it IS active now, whoever is told
    if (revoked) return StageResult::UNAUTHORIZED;
    ack_valid_ = true;
    ack_principal_ = principal;
    ack_session_ = session;
    ack_revision_ = revision;
    return StageResult::OK;
}

bool ManifestStaging::take_ack(uint32_t principal, uint32_t session, uint64_t *revision) {
    if (!ack_valid_ || principal == 0 || principal != ack_principal_ || session != ack_session_) return false;
    ack_valid_ = false;
    if (revision) *revision = ack_revision_;
    return true;
}

}  // namespace smarthome
