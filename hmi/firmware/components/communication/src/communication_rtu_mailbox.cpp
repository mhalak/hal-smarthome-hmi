#include "communication_rtu_mailbox.h"

#include <string.h>

#include "communication_rtu_mapped.h"

namespace smarthome {
namespace detail {
namespace {
enum { kIllegalFunction = 1, kIllegalAddress = 2, kIllegalValue = 3, kServerFailure = 4, kMaxWords = 125 };
enum { kOpBegin = 1, kOpChunk, kOpCommit, kOpAbort };
}  // namespace

void MailboxOps::init(int32_t base, const MailboxHost *host)
{
    base_ = base;
    host_ = host ? *host : MailboxHost{nullptr, nullptr, nullptr};
    memset(reply_, 0, sizeof reply_);
    reply_owner_ = 0;
    checked_ = fault_ = false;
    checked_revision_ = 0;
}

bool MailboxOps::touches(uint32_t address, uint32_t count) const
{
    if (!enabled() || count == 0) return false;
    const uint32_t first = (uint32_t)base_, last = first + COMM_MBOX_WORDS - 1;
    return address <= last && address + count - 1 >= first;
}

void MailboxOps::check_layout(Core &core, comm_diagnostics_t &diag)
{
    gmr_t *registry = core.registry();
    if (!enabled()) return;
    gmr_versions_t before, after;
    const bool revision_known = registry && gmr_versions(registry, &before) == GMR_OK;
    if (revision_known && checked_ && before.revision == checked_revision_) return;

    /* Never reuse a clear result for an unverified revision. Retry on the next request or tick. */
    checked_ = false;
    fault_ = true;
    diag.rtu_mailbox_layout_fault = 1;
    if (!revision_known) return;
    bool clear = true;
    const uint32_t first = (uint32_t)base_;
    for (uint32_t a = first; a < first + COMM_MBOX_WORDS && clear; a++) {
        gmr_handle_t h;
        uint16_t offset;
        /* Any answer but "nothing mapped here" is a collision (a denied entity is still there). */
        if (gmr_find_by_modbus(registry, GMR_SYSTEM, GMR_ACCESS_READ, (uint16_t)a, &h, &offset, nullptr, nullptr) != GMR_NOT_FOUND) clear = false;
    }
    if (gmr_versions(registry, &after) != GMR_OK || after.revision != before.revision) return;   /* raced: look again later */
    checked_ = true;
    checked_revision_ = after.revision;
    fault_ = !clear;
    diag.rtu_mailbox_layout_fault = fault_ ? 1 : 0;
}

void MailboxOps::set_reply(uint32_t principal, const char *text, size_t length)
{
    memset(reply_, 0, sizeof reply_);
    if (length > COMM_MBOX_MAX_REPLY) length = COMM_MBOX_MAX_REPLY;
    reply_[0] = (uint16_t)length;
    for (size_t i = 0; i < length; i++) {
        const uint16_t b = (uint8_t)text[i];
        reply_[1 + i / 2] |= (i % 2 == 0) ? (uint16_t)(b << 8) : b;
    }
    reply_owner_ = principal;
}

size_t MailboxOps::write(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc, uint16_t address,
                         const uint16_t *values, int count, uint8_t *resp, size_t cap)
{
    (void)cap;
    check_layout(core, diag);
    if (fault_) { diag.rtu_mailbox_faults++; diag.rtu_access_denied++; return modbus_exception(resp, slave, fc, kIllegalAddress, diag); }
    /* Exactly one FC16 of the whole request area. Everything else (FC06, partial, overlapping, the reply) is refused. */
    if (fc != 16 || (uint32_t)address != (uint32_t)base_ || count != COMM_MBOX_REQUEST_WORDS) {
        diag.rtu_mailbox_denied++;
        diag.rtu_access_denied++;
        return modbus_exception(resp, slave, fc, kIllegalAddress, diag);
    }
    const uint16_t opcode = values[0], length = values[49];
    bool ok = opcode >= kOpBegin && opcode <= kOpAbort && length >= 1 && length <= COMM_MBOX_MAX_REQUEST;
    uint8_t bytes[COMM_MBOX_MAX_REQUEST] = {};
    for (int i = 0; ok && i < 2 * (COMM_MBOX_REQUEST_WORDS - 2); i++) {
        const uint8_t b = (uint8_t)((i % 2 == 0) ? (values[1 + i / 2] >> 8) : (values[1 + i / 2] & 0xFF));
        if (i < length) bytes[i] = b;
        else if (b != 0) ok = false;                          /* padding must be zero */
    }
    if (!ok) { diag.rtu_write_rejected++; return modbus_exception(resp, slave, fc, kIllegalValue, diag); }

    static const char *const kSteps[] = {"", "begin", "chunk", "commit", "abort"};
    diag.rtu_mailbox_requests++;
    diag.rtu_frames_ok++;
    memset(reply_, 0, sizeof reply_);                         /* the previous reply is replaced as a whole */
    reply_owner_ = 0;
    WireReply out;
    const uint32_t principal = host_.request(host_.ctx, now_ms, kSteps[opcode], bytes, length, &out);
    if (out.length) set_reply(principal, out.text, out.length);
    return 0;
}

size_t MailboxOps::read(Core &core, comm_diagnostics_t &diag, uint8_t slave, uint8_t fc, uint16_t address, uint16_t count,
                        uint8_t *resp, size_t cap)
{
    if (fc != 3) { diag.rtu_mailbox_denied++; return modbus_exception(resp, slave, fc, kIllegalFunction, diag); }
    if (count < 1 || count > kMaxWords) return modbus_exception(resp, slave, fc, kIllegalValue, diag);
    if (cap < 5u + 2u * count) return modbus_exception(resp, slave, fc, kServerFailure, diag);
    check_layout(core, diag);
    if (fault_) { diag.rtu_mailbox_faults++; return modbus_exception(resp, slave, fc, kServerFailure, diag); }
    const uint32_t first = (uint32_t)address - (uint32_t)base_;   /* address may lie below base: wraps to a huge value */
    if ((uint32_t)address < (uint32_t)base_ || first < COMM_MBOX_REPLY_AT || first + count > COMM_MBOX_WORDS) {
        diag.rtu_mailbox_denied++;
        diag.rtu_access_denied++;
        return modbus_exception(resp, slave, fc, kIllegalAddress, diag);
    }
    const uint32_t principal = host_.principal(host_.ctx);
    if (principal == 0 || (reply_[0] != 0 && principal != reply_owner_)) {     /* the reply is for the requester only */
        diag.rtu_mailbox_denied++;
        diag.rtu_access_denied++;
        return modbus_exception(resp, slave, fc, kIllegalAddress, diag);
    }
    resp[0] = slave; resp[1] = fc; resp[2] = (uint8_t)(2 * count);
    for (int i = 0; i < count; i++) {
        const uint16_t w = reply_[first - COMM_MBOX_REPLY_AT + i];
        resp[3 + 2 * i] = (uint8_t)(w >> 8);
        resp[4 + 2 * i] = (uint8_t)w;
    }
    diag.rtu_mailbox_reply_reads++;
    return modbus_seal(resp, 3 + 2u * count);
}

}  // namespace detail
}  // namespace smarthome
