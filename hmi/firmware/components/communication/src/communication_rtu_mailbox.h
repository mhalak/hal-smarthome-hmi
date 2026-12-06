#ifndef SMARTHOME_COMMUNICATION_RTU_MAILBOX_H
#define SMARTHOME_COMMUNICATION_RTU_MAILBOX_H

/* Staged manifest delivery over Modbus RTU (#22, #71). Private to the communication layer.
 *
 * The HMI is a slave and never originates a frame, so a master delivers a manifest through a small request/reply
 * mailbox. It carries exactly the ManifestWire frames of the MQTT ingress (same bytes, same shared fixture); only the
 * framing differs. One configured base address (deployment setting; absent = off) opens an 83-register span:
 *
 *   base + 0       opcode        1 BEGIN  2 CHUNK  3 COMMIT  4 ABORT      (the step the frame belongs to)
 *   base + 1..48   request bytes ASCII, high byte first, at most 96, NUL padded
 *   base + 49      request length in bytes, 1..96
 *   base + 50      reply length in bytes; 0 = no reply
 *   base + 51..82  reply bytes   ASCII, high byte first, at most 64, NUL padded
 *
 * Writes: exactly ONE FC16 of base+0..49 (50 registers) is a request. FC06, a partial or longer write, a write that
 * starts inside the span or runs out of it, and any write to the reply are exception 2. A bad opcode, a length outside
 * 1..96 or a non-zero padding byte is exception 3 and changes nothing. Reads: FC03 of base+50..82 (any part of it, one
 * coherent snapshot); the request area is write only (exception 2) and FC04 is exception 1. A lexically bad frame is the
 * wire's business: it is answered with an err reply, never an exception.
 *
 * Authority. Default deny: without an injected ManifestAuthority the span is not claimed at all (the addresses fall
 * through to the mapped path like any unassigned register). With one, the injected principal(ctx, RTU) is asked for
 * EVERY request and EVERY reply read; 0 (unauthenticated) is refused. A reply is for the principal that made the request
 * (or, for an "applied" answer, delivered the manifest): any other reader is exception 2. A new accepted request
 * replaces the previous reply as a whole; start/stop drop it, so a reply of an earlier run is never shown.
 *
 * Fail closed: the span must never overlap a registry-mapped value. Checked at start (COMM_ERR_LAYOUT) and again for every
 * structural revision that is seen on a request or tick. While an overlap exists or the revision cannot be verified, the whole span answers exception 4
 * (reads) / 2 (writes), nothing reaches the conflicting words, and the fault is exposed in the diagnostics.
 */
#include "communication_core.h"
#include "communication_manifest_wire.h"

namespace smarthome {
namespace detail {

enum { COMM_MBOX_WORDS = 83, COMM_MBOX_REQUEST_WORDS = 50, COMM_MBOX_REPLY_AT = 50, COMM_MBOX_REPLY_WORDS = 33,
       COMM_MBOX_MAX_REQUEST = 96, COMM_MBOX_MAX_REPLY = 64 };

/* What the adapter lends the mailbox: the management port behind an injected authority. */
struct MailboxHost {
    void *ctx;
    /* Runs one request (`step` = begin|chunk|commit|abort). Fills `out` and returns the principal it ran under. */
    uint32_t (*request)(void *ctx, uint64_t now_ms, const char *step, const uint8_t *payload, size_t length, WireReply *out);
    /* The authenticated principal of the ingress right now (0 = none); asked for every reply read. */
    uint32_t (*principal)(void *ctx);
};

class MailboxOps {
public:
    /* base < 0 or a null host disables it (the span is then not claimed). */
    void init(int32_t base, const MailboxHost *host);
    bool enabled() const { return base_ >= 0 && host_.request && host_.principal; }
    /* True when [address, address+count) touches the span at all. */
    bool touches(uint32_t address, uint32_t count) const;
    /* Re-checks the span against the registry whenever its structural revision changed (cheap otherwise). */
    void check_layout(Core &core, comm_diagnostics_t &diag);
    /* A request write. 0 = accepted (the caller echoes address + quantity); otherwise the exception frame length. */
    size_t write(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc, uint16_t address,
                 const uint16_t *values, int count, uint8_t *resp, size_t cap);
    size_t read(Core &core, comm_diagnostics_t &diag, uint8_t slave, uint8_t fc, uint16_t address, uint16_t count,
                uint8_t *resp, size_t cap);
    /* The owner's answer to a delivered manifest ("applied"), addressed to the principal that delivered it. */
    void set_reply(uint32_t principal, const char *text, size_t length);
    bool layout_fault() const { return fault_; }

private:
    int32_t base_ = -1;
    MailboxHost host_ = {nullptr, nullptr, nullptr};
    uint16_t reply_[COMM_MBOX_REPLY_WORDS] = {};   /* [0] length, [1..32] bytes high byte first */
    uint32_t reply_owner_ = 0;
    bool checked_ = false, fault_ = false;
    uint64_t checked_revision_ = 0;
};

}  // namespace detail
}  // namespace smarthome
#endif
