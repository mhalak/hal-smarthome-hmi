#ifndef SMARTHOME_COMMUNICATION_RTU_DIRECTORY_H
#define SMARTHOME_COMMUNICATION_RTU_DIRECTORY_H

/* Read-only registry directory over Modbus RTU (#71). Private to the communication layer.
 *
 * One configured base address (deployment setting; absent = off) opens a self-describing window of
 * 16 + 105 * capacity words, `capacity` being the registry's slot count:
 *
 *   base + 0                      header (16 words)
 *   base + 16                     quality,  1 word per slot (handle-1)
 *   base + 16 + C                 metadata, 16 words per slot
 *   base + 16 + 17 * C            name,     48 words per slot (96 bytes)
 *   base + 16 + 65 * C            display,  32 words per slot (64 bytes)
 *   base + 16 + 97 * C            unit,      8 words per slot (16 bytes)
 *
 *   header:   0 version(1)  1 capacity  2 readable entity count  3 quality offset  4 metadata offset
 *             5 metadata words  6 name offset  7 name words  8..11 structural revision (high word
 *             first)  12 display offset  13 display words  14 unit offset  15 unit words
 *   quality:  0 missing, 1 valid, 2 stale, 3 invalid; 0 also for an unreadable or unused slot
 *   metadata: 0 state (1 active; an all-zero record is an inactive or unreadable slot)  1 canonical
 *             type  2 wire type<<12 | word order<<8 | decimals  3 value address  4 value words
 *             5 access bits (1 readable, 2 writable, 4 physically mapped; for the transport)
 *             6..7 max age ms (high word first)  8..11 structural revision
 *             12 name byte length  13 display byte length  14 unit byte length  15 reserved 0
 *   strings:  the bytes as stored (high byte first in each word), exactly `length` bytes, then NUL padding
 *
 * Only entities the transport may read are described; nothing else leaks. Every request is served
 * from gmr_directory_page calls fenced by ONE structural revision: a directory change under the
 * request is exception 6, never a mix of two revisions. The window is read-only (every write is
 * exception 2) and needs no heartbeat. Pages are structurally consistent only, not a sample snapshot.
 *
 * Fail closed: the window must never overlap a registry-mapped value. This is checked at start and
 * again for every structural revision that is seen (on a request or a tick). While an overlap exists
 * the whole window answers exception 4 (reads) / 2 (writes) and the fault is exposed in the
 * diagnostics; nothing is silently shadowed, and no mapped operation reaches the conflicting words.
 */
#include "communication_core.h"

namespace smarthome {
namespace detail {

enum { COMM_DIR_HEADER_WORDS = 16, COMM_DIR_META_WORDS = 16, COMM_DIR_NAME_WORDS = 48, COMM_DIR_DISPLAY_WORDS = 32,
       COMM_DIR_UNIT_WORDS = 8, COMM_DIR_VERSION = 1,
       COMM_DIR_WORDS_PER_SLOT = 1 + COMM_DIR_META_WORDS + COMM_DIR_NAME_WORDS + COMM_DIR_DISPLAY_WORDS + COMM_DIR_UNIT_WORDS };

class DirectoryOps {
public:
    /* base < 0 disables it. words() is the size of the window for a registry of `capacity` slots. */
    void init(int32_t base, uint32_t capacity);
    static uint32_t words(uint32_t capacity) { return COMM_DIR_HEADER_WORDS + COMM_DIR_WORDS_PER_SLOT * capacity; }
    bool enabled() const { return base_ >= 0; }
    /* True when [address, address+count) touches the window at all. */
    bool touches(uint32_t address, uint32_t count) const;
    /* Answers a read request that touches the window (response, or an exception). */
    /* Re-checks the window against the registry whenever its structural revision changed (cheap
     * otherwise). Sets the fault flag and diag.rtu_directory_layout_fault. Called on requests and ticks. */
    void check_layout(Core &core, comm_diagnostics_t &diag);
    bool layout_fault() const { return fault_; }
    size_t read(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc, uint16_t address,
                uint16_t count, uint8_t *resp, size_t cap);

private:
    int32_t base_ = -1;
    uint32_t capacity_ = 0;
    bool scan(gmr_t *registry, uint64_t *revision) const;   /* true: clear of every mapped value */
    bool checked_ = false, fault_ = false;
    uint64_t checked_revision_ = 0;
    gmr_directory_row_t rows_[GMR_DIRECTORY_PAGE_MAX];
};

}  // namespace detail
}  // namespace smarthome
#endif
