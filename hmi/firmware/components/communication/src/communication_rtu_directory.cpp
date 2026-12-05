#include "communication_rtu_directory.h"

#include <string.h>

#include "communication_rtu_mapped.h"

namespace smarthome {
namespace detail {
namespace {
enum { kIllegalAddress = 2, kIllegalValue = 3, kServerFailure = 4, kServerBusy = 6, kMaxWords = 125 };

void put64(uint16_t *w, uint64_t v)
{
    for (int i = 0; i < 4; i++) w[i] = (uint16_t)(v >> (48 - 16 * i));
}
}  // namespace

void DirectoryOps::init(int32_t base, uint32_t capacity)
{
    base_ = base;
    capacity_ = capacity;
}

bool DirectoryOps::touches(uint32_t address, uint32_t count) const
{
    if (!enabled() || count == 0) return false;
    const uint32_t first = (uint32_t)base_, last = first + words(capacity_) - 1;
    return address <= last && address + count - 1 >= first;
}

bool DirectoryOps::scan(gmr_t *registry, uint64_t *revision) const
{
    gmr_versions_t before, after;
    if (gmr_versions(registry, &before) != GMR_OK) return false;
    const uint32_t first = (uint32_t)base_, last = first + words(capacity_) - 1;
    bool clear = true;
    for (uint32_t a = first; a <= last && clear; a++) {
        gmr_handle_t h;
        uint16_t offset;
        /* Any answer but "nothing mapped here" counts as a collision (a denied entity is still there). */
        if (gmr_find_by_modbus(registry, GMR_SYSTEM, GMR_ACCESS_READ, (uint16_t)a, &h, &offset, nullptr, nullptr) != GMR_NOT_FOUND) clear = false;
    }
    if (gmr_versions(registry, &after) != GMR_OK || after.revision != before.revision) { *revision = 0; return false; }   /* changed under the scan: not cached */
    *revision = after.revision;
    return clear;
}

void DirectoryOps::check_layout(Core &core, comm_diagnostics_t &diag)
{
    gmr_t *registry = core.registry();
    if (!enabled() || !registry) return;
    gmr_versions_t v;
    if (gmr_versions(registry, &v) != GMR_OK) return;
    if (checked_ && v.revision == checked_revision_) return;
    uint64_t revision = 0;
    const bool clear = scan(registry, &revision);
    if (revision == 0) return;                      /* a change raced the scan: look again at the next request or tick */
    checked_ = true;
    checked_revision_ = revision;
    fault_ = !clear;
    diag.rtu_directory_layout_fault = fault_ ? 1 : 0;
}

size_t DirectoryOps::read(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc,
                          uint16_t address, uint16_t count, uint8_t *resp, size_t cap)
{
    if (count < 1 || count > kMaxWords) return modbus_exception(resp, slave, fc, kIllegalValue, diag);
    if (cap < 5u + 2u * count) return modbus_exception(resp, slave, fc, kServerFailure, diag);
    const uint32_t total = words(capacity_);
    if ((uint32_t)address < (uint32_t)base_ || ((uint32_t)address - (uint32_t)base_) + count > total) {   /* stay inside the window */
        diag.rtu_access_denied++;
        return modbus_exception(resp, slave, fc, kIllegalAddress, diag);
    }
    const uint32_t first = (uint32_t)address - (uint32_t)base_;
    gmr_t *registry = core.registry();
    if (!registry) return modbus_exception(resp, slave, fc, kServerFailure, diag);
    check_layout(core, diag);
    if (fault_) { diag.rtu_directory_faults++; return modbus_exception(resp, slave, fc, kServerFailure, diag); }

    /* Per-slot regions, in window order. stride 1 = quality, 16 = metadata, then three string regions. */
    struct Region { uint32_t start, stride; } regions[5];
    uint32_t at = COMM_DIR_HEADER_WORDS;
    const uint32_t strides[5] = {1, COMM_DIR_META_WORDS, COMM_DIR_NAME_WORDS, COMM_DIR_DISPLAY_WORDS, COMM_DIR_UNIT_WORDS};
    for (int i = 0; i < 5; i++) { regions[i].start = at; regions[i].stride = strides[i]; at += strides[i] * capacity_; }
    uint16_t out[kMaxWords];
    memset(out, 0, sizeof out);

    /* The slots this request touches (1-based handles). */
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    const uint32_t end = first + count;                                    /* exclusive */
    for (const Region &r : regions) {
        const uint32_t r_end = r.start + r.stride * capacity_;
        if (first >= r_end || end <= r.start) continue;
        const uint32_t a = first > r.start ? first : r.start, b = (end < r_end ? end : r_end) - 1;
        const uint32_t h0 = (a - r.start) / r.stride + 1, h1 = (b - r.start) / r.stride + 1;
        if (h0 < lo) lo = h0;
        if (h1 > hi) hi = h1;
    }

    /* One revision for the whole request: the first page fixes it, every other page must match it. */
    gmr_directory_page_t page;
    gmr_result_t result = gmr_directory_page(registry, GMR_TRANSPORT, "", GMR_PREFIX, 0, nullptr, now_ms, rows_, 1, &page);
    if (result != GMR_OK) return modbus_exception(resp, slave, fc, kServerFailure, diag);
    const uint64_t revision = page.revision;
    const size_t readable = page.total_matches;
    if (revision != checked_revision_) {                  /* a registration since the check: look again before serving */
        check_layout(core, diag);
        if (fault_) { diag.rtu_directory_faults++; return modbus_exception(resp, slave, fc, kServerFailure, diag); }
        if (revision != checked_revision_) { diag.rtu_revision_conflicts++; return modbus_exception(resp, slave, fc, kServerBusy, diag); }
    }

    const uint16_t header[COMM_DIR_HEADER_WORDS] = {
        COMM_DIR_VERSION, (uint16_t)capacity_, (uint16_t)readable, (uint16_t)regions[0].start, (uint16_t)regions[1].start,
        COMM_DIR_META_WORDS, (uint16_t)regions[2].start, COMM_DIR_NAME_WORDS, (uint16_t)(revision >> 48), (uint16_t)(revision >> 32),
        (uint16_t)(revision >> 16), (uint16_t)revision, (uint16_t)regions[3].start, COMM_DIR_DISPLAY_WORDS,
        (uint16_t)regions[4].start, COMM_DIR_UNIT_WORDS};
    for (uint32_t i = first; i < end && i < COMM_DIR_HEADER_WORDS; i++) out[i - first] = header[i];

    auto put_string = [&](const Region &r, uint32_t slot, const char *text, size_t length, uint32_t words_cap) {
        const uint32_t w0 = r.start + r.stride * slot;
        for (uint32_t w = 0; w < words_cap; w++) {
            if (w0 + w < first || w0 + w >= end) continue;
            const uint8_t hi_b = 2 * w < length ? (uint8_t)text[2 * w] : 0, lo_b = 2 * w + 1 < length ? (uint8_t)text[2 * w + 1] : 0;
            out[w0 + w - first] = (uint16_t)((hi_b << 8) | lo_b);
        }
    };

    if (hi != 0) {
        gmr_handle_t after = lo - 1;
        bool more = true;
        while (more) {
            result = gmr_directory_page(registry, GMR_TRANSPORT, "", GMR_PREFIX, after, &revision, now_ms, rows_,
                                        GMR_DIRECTORY_PAGE_MAX, &page);
            if (result == GMR_CONFLICT) { diag.rtu_revision_conflicts++; return modbus_exception(resp, slave, fc, kServerBusy, diag); }
            if (result != GMR_OK || page.revision != revision) return modbus_exception(resp, slave, fc, kServerFailure, diag);
            for (size_t i = 0; i < page.written; i++) {
                const gmr_directory_row_t &row = rows_[i];
                const gmr_descriptor_t &d = row.descriptor;
                const gmr_handle_t h = d.handle;
                if (h > hi) { more = false; break; }
                const uint32_t slot = h - 1;
                after = h;
                if (regions[0].start + slot >= first && regions[0].start + slot < end) out[regions[0].start + slot - first] = (uint16_t)row.sample.quality;
                const size_t name_len = strnlen(d.name, sizeof d.name), display_len = strnlen(d.display_name, sizeof d.display_name),
                             unit_len = strnlen(d.unit, sizeof d.unit);
                uint16_t meta[COMM_DIR_META_WORDS] = {};
                meta[0] = 1;
                meta[1] = (uint16_t)d.type;
                meta[2] = (uint16_t)(((unsigned)d.wire_type << 12) | ((unsigned)d.word_order << 8) | d.decimals);
                meta[3] = d.modbus_mapped ? d.modbus_address : 0;
                meta[4] = d.modbus_mapped ? d.modbus_words : 0;
                meta[5] = (uint16_t)(1u | ((d.write_mask & GMR_TRANSPORT) ? 2u : 0u) | (d.modbus_mapped ? 4u : 0u));
                meta[6] = (uint16_t)(d.max_age_ms >> 16);
                meta[7] = (uint16_t)d.max_age_ms;
                put64(&meta[8], revision);
                meta[12] = (uint16_t)name_len; meta[13] = (uint16_t)display_len; meta[14] = (uint16_t)unit_len;
                const uint32_t m_first = regions[1].start + COMM_DIR_META_WORDS * slot;
                for (int w = 0; w < COMM_DIR_META_WORDS; w++)
                    if (m_first + w >= first && m_first + w < end) out[m_first + w - first] = meta[w];
                put_string(regions[2], slot, d.name, name_len, COMM_DIR_NAME_WORDS);
                put_string(regions[3], slot, d.display_name, display_len, COMM_DIR_DISPLAY_WORDS);
                put_string(regions[4], slot, d.unit, unit_len, COMM_DIR_UNIT_WORDS);
            }
            if (more) {
                more = page.has_more && page.written != 0;
                if (more) after = page.next_after;
            }
        }
    }

    resp[0] = slave; resp[1] = fc; resp[2] = (uint8_t)(2 * count);
    for (int i = 0; i < count; i++) { resp[3 + 2 * i] = (uint8_t)(out[i] >> 8); resp[4 + 2 * i] = (uint8_t)out[i]; }
    diag.rtu_directory_reads++;
    return modbus_seal(resp, 3 + 2u * count);
}

}  // namespace detail
}  // namespace smarthome
