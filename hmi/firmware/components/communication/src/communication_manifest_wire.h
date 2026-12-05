#ifndef SMARTHOME_COMMUNICATION_MANIFEST_WIRE_H
#define SMARTHOME_COMMUNICATION_MANIFEST_WIRE_H
// Staged manifest delivery wire framing v1 (#71). PRIVATE to the communication component, not wired to any transport:
// no topic is subscribed, the principal is supplied by the caller and nothing here authenticates anyone. Production
// provisioning stays disabled (default deny); this exists so the contract, the shared fixture and the host tests are
// settled before the transport owner can enforce a verified management identity.
//
// Requests (suffix of the reserved management namespace; every payload is `;`-separated lowercase ASCII, `v1` first,
// at most COMM_MANIFEST_MAX_FRAME bytes, numbers are plain decimal without sign, spaces or leading zeros):
//   begin   v1;<session>;<revision>;<total>;<crc32 as 8 lowercase hex>
//   chunk   v1;<session>;<offset>;<data as lowercase hex, 1..24 bytes>
//   commit  v1;<session>
//   abort   v1;<session>
// Reply (one per request, QoS 0, not retained, at most COMM_MANIFEST_REPLY_MAX bytes):
//   v1;<session>;<step>;ok               step = begin|chunk|commit|abort|applied
//   v1;<session>;<step>;err;<code>       code = bad_request|busy|no_session|wrong_session|range|gap|overlap|conflict|
//                                               incomplete|crc|stale|timeout|unauthorized|disabled|apply_failed|not_ready
// The session echoed is the one that was parsed; a frame that is not lexically valid is answered with session 0.
// Malformed input is rejected, never truncated or repaired. `applied` is produced ONLY by finish_apply(), after the
// configuration owner reported a verified, durable activation outside this class (no storage under a transport lock).
// The manifest body is opaque here: communication frames and delivers bytes, configuration decodes them against the
// trusted schema. Not thread safe: the owner serializes calls.
#include <stddef.h>
#include <stdint.h>

#include "communication_manifest_stage.h"

enum {
    COMM_MANIFEST_MAX_FRAME = 96,
    COMM_MANIFEST_REPLY_MAX = 64
};

namespace smarthome {

struct WireReply {
    char text[COMM_MANIFEST_REPLY_MAX];
    size_t length = 0;
    WireReply() { text[0] = '\0'; }
};

class ManifestWire {
public:
    ManifestStaging &stage() { return stage_; }
    // false: `suffix` is not a management request (nothing to answer) or `out` is null. true: `out` holds the reply.
    bool on_message(uint64_t now_ms, uint32_t principal, const char *suffix, const uint8_t *payload, size_t length, WireReply *out);
    // Owner side, each call inside the owner's serialization; the activation happens between the two, outside this class.
    StageResult claim_apply(uint64_t now_ms, StageJob *job) { return stage_.claim_apply(now_ms, job); }
    StageResult finish_apply(const StageJob &job, int status, WireReply *out);

private:
    ManifestStaging stage_;
};

const char *stage_result_code(StageResult r);

}  // namespace smarthome
#endif
