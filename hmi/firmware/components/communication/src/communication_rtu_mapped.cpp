#include "communication_rtu_mapped.h"

#include <string.h>

#include "communication_rtu.h"
#include "communication_wire.h"

namespace smarthome {
namespace detail {
namespace {
enum { kIllegalAddress = 2, kIllegalValue = 3, kServerFailure = 4, kServerBusy = 6 };
}

size_t modbus_seal(uint8_t *buf, size_t n)
{
    const uint16_t crc = modbus_crc16(buf, n);
    buf[n] = (uint8_t)crc;
    buf[n + 1] = (uint8_t)(crc >> 8);
    return n + 2;
}

size_t modbus_exception(uint8_t *buf, uint8_t slave, uint8_t fc, uint8_t code, comm_diagnostics_t &diag)
{
    diag.rtu_exceptions++;
    buf[0] = slave; buf[1] = (uint8_t)(fc | 0x80); buf[2] = code;
    return modbus_seal(buf, 3);
}

uint8_t MappedOps::resolve(Core &core, comm_diagnostics_t &diag, gmr_access_t access, uint16_t address,
                           uint16_t count, uint64_t *revision)
{
    gmr_t *registry = core.registry();
    span_count_ = 0;
    if (!registry) return kServerFailure;
    const uint32_t end = (uint32_t)address + count;
    /* A span that runs past 0xFFFF is refused whole, before any lookup: addresses never wrap to 0. */
    if (end > 0x10000u) { diag.rtu_access_denied++; return kIllegalAddress; }
    uint64_t first_revision = 0;
    uint32_t a = address;
    while (a < end) {
        if (span_count_ == COMM_MAPPED_MAX_ENTITIES) return kIllegalValue;
        gmr_handle_t handle = 0;
        uint16_t offset = 0;
        uint64_t rev = 0;
        Span &s = spans_[span_count_];
        /* The descriptor comes from the lookup itself (same lock, only after this operation's access
         * check), so a write-only entity needs no read permission and nothing bypasses the policy. */
        const gmr_result_t found = gmr_find_by_modbus(registry, GMR_TRANSPORT, access, (uint16_t)a, &handle, &offset, &rev, &s.desc);
        if (found != GMR_OK || offset != 0) { diag.rtu_access_denied++; return kIllegalAddress; }
        if (span_count_ == 0) first_revision = rev;
        else if (rev != first_revision) { diag.rtu_revision_conflicts++; return kServerBusy; }   /* ONE revision for the whole request */
        s.handle = handle;
        s.address = (uint16_t)a;
        s.words = s.desc.modbus_words;
        if (a + s.words > end) { diag.rtu_access_denied++; return kIllegalAddress; }      /* ends inside a value */
        if (access == GMR_ACCESS_WRITE && core.owns(handle)) {                              /* one producer path per entity */
            diag.rtu_access_denied++;
            return kIllegalAddress;
        }
        span_count_++;
        a += s.words;
    }
    *revision = first_revision;
    return 0;
}

size_t MappedOps::read(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc,
                       uint16_t address, uint16_t count, uint8_t *resp, size_t cap)
{
    if (count < 1 || count > COMM_MAPPED_MAX_WORDS) return modbus_exception(resp, slave, fc, kIllegalValue, diag);
    if (cap < 5u + 2u * count) return modbus_exception(resp, slave, fc, kServerFailure, diag);   /* cap >= 8: the caller checked */
    uint64_t revision = 0;
    const uint8_t code = resolve(core, diag, GMR_ACCESS_READ, address, count, &revision);
    if (code) return modbus_exception(resp, slave, fc, code, diag);
    for (int i = 0; i < span_count_; i++) handles_[i] = spans_[i].handle;
    const gmr_result_t r = gmr_read_batch_fenced(core.registry(), GMR_TRANSPORT, handles_, (size_t)span_count_, now_ms,
                                                 revision, samples_, nullptr);
    if (r == GMR_CONFLICT) { diag.rtu_revision_conflicts++; return modbus_exception(resp, slave, fc, kServerBusy, diag); }
    if (r != GMR_OK) { diag.rtu_unavailable++; return modbus_exception(resp, slave, fc, kServerFailure, diag); }
    uint16_t words[COMM_MAPPED_MAX_WORDS];
    for (int i = 0; i < span_count_; i++) {
        /* A missing, stale or invalid value is unavailable, never a number. One of them fails the whole read. */
        if (samples_[i].quality != GMR_VALID ||
            comm_wire_encode(&spans_[i].desc, &samples_[i], words + (spans_[i].address - address)) != COMM_WIRE_OK) {
            diag.rtu_unavailable++;
            return modbus_exception(resp, slave, fc, kServerFailure, diag);
        }
    }
    resp[0] = slave; resp[1] = fc; resp[2] = (uint8_t)(2 * count);
    for (int i = 0; i < count; i++) { resp[3 + 2 * i] = (uint8_t)(words[i] >> 8); resp[4 + 2 * i] = (uint8_t)words[i]; }
    diag.rtu_mapped_reads++;
    return modbus_seal(resp, 3 + 2u * count);
}

size_t MappedOps::write(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc,
                        uint16_t address, const uint16_t *values, uint16_t count, uint8_t *resp, size_t cap)
{
    (void)cap;                                             /* the caller guarantees room for the echo */
    uint64_t revision = 0;
    const uint8_t code = resolve(core, diag, GMR_ACCESS_WRITE, address, count, &revision);
    if (code) return modbus_exception(resp, slave, fc, code, diag);
    /* Validate and convert everything before anything is written. */
    for (int i = 0; i < span_count_; i++) {
        gmr_sample_t sample;
        if (comm_wire_decode(&spans_[i].desc, values + (spans_[i].address - address), &sample) != COMM_WIRE_OK) {
            diag.rtu_write_rejected++;
            return modbus_exception(resp, slave, fc, kIllegalValue, diag);
        }
        sample.received_ms = now_ms;
        updates_[i].handle = spans_[i].handle;
        updates_[i].sample = sample;
    }
    /* Liveness policy: a mapped value is only as fresh as the current session. Without a heartbeat in
     * this session (never seen, expired, or after a loss) a write would publish a VALID value nobody
     * vouches for, so it is refused as "busy, try again" and nothing is written. A repeated or late
     * heartbeat alone revives nothing; the writer simply sends its values again once the source is alive. */
    core.expire(now_ms);
    if (!core.source_alive()) {
        diag.rtu_source_not_alive++;
        return modbus_exception(resp, slave, fc, kServerBusy, diag);
    }
    const gmr_result_t r = gmr_write_batch_fenced(core.registry(), GMR_TRANSPORT, updates_, (size_t)span_count_, revision);
    if (r == GMR_CONFLICT) { diag.rtu_revision_conflicts++; return modbus_exception(resp, slave, fc, kServerBusy, diag); }
    if (r != GMR_OK) {                                     /* e.g. a clock behind the registry's: refused, never acknowledged */
        core.note_failure((int32_t)r);
        diag.updates_rejected++;
        return modbus_exception(resp, slave, fc, kServerFailure, diag);
    }
    for (int i = 0; i < span_count_; i++) core.note_mapped_written(spans_[i].handle);
    diag.rtu_mapped_writes++;
    diag.updates_accepted++;
    return 0;                                              /* success: the caller echoes the request */
}

}  // namespace detail
}  // namespace smarthome
