// Transport-owned query of the FULL configured RTU spans (#71, consumed by #53 before boot/activation):
// the legacy bank and the registry directory window, including unused capacity, with overflow and overlap validation.
// Pure configuration arithmetic: no registry access, no adapter state. Synthetic ranges only; production addresses
// stay unassigned.
#include <cstdio>
#include <cstring>

#include "communication_adapter.h"
#include "communication_adapter_c.h"
#include "fixture_types.h"
#include <initializer_list>

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL rtu_spans_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

enum { HEADER = 16, PER_SLOT = 105 };       // restated from the documented layout, independent of the implementation
static uint32_t dir_words(uint32_t capacity) { return HEADER + PER_SLOT * capacity; }

static comm_mapping_t with_bank(const comm_mapping_t *m, int32_t base, uint8_t commit) {
    comm_mapping_t c = *m;
    c.rtu_bank_base = base;
    c.rtu_commit_offset = commit;
    return c;
}

static void nothing_configured(const comm_mapping_t *m) {
    comm_mapping_t unassigned = with_bank(m, -1, 10);
    comm_span_t out[2];
    size_t n = 99;
    CHECK(comm_rtu_reserved_spans(&unassigned, -1, 32, out, 2, &n) == COMM_OK);
    CHECK(n == 0);
}

static void legacy_only(const comm_mapping_t *m) {
    comm_span_t out[2];
    size_t n = 0;
    CHECK(comm_rtu_reserved_spans(m, -1, 32, out, 2, &n) == COMM_OK);          // fixture bank: base 100, commit offset 10
    CHECK(n == 1 && out[0].kind == COMM_SPAN_RTU_LEGACY_BANK && out[0].first == 100 && out[0].words == 11);
    comm_mapping_t edge = with_bank(m, 0xFFFF - 11 + 1, 10);                   // last register is exactly 0xFFFF
    CHECK(comm_rtu_reserved_spans(&edge, -1, 32, out, 2, &n) == COMM_OK && n == 1 && out[0].first + out[0].words - 1 == 0xFFFF);
    comm_mapping_t over = with_bank(m, 0xFFFF - 11 + 2, 10);                   // one register past 0xFFFF
    n = 7;
    CHECK(comm_rtu_reserved_spans(&over, -1, 32, out, 2, &n) == COMM_ERR_LAYOUT && n == 0);
    comm_mapping_t huge = with_bank(m, 0x10000, 10);
    CHECK(comm_rtu_reserved_spans(&huge, -1, 32, out, 2, &n) == COMM_ERR_LAYOUT);
    comm_mapping_t too_small = with_bank(m, 100, 3);                           // commit offset must lie beyond the header
    CHECK(comm_rtu_reserved_spans(&too_small, -1, 32, out, 2, &n) == COMM_ERR_LAYOUT);
}

static void directory_covers_the_whole_capacity(const comm_mapping_t *m) {
    comm_mapping_t unassigned = with_bank(m, -1, 10);
    comm_span_t out[2];
    size_t n = 0;
    for (uint32_t cap : {1u, 32u, 256u}) {
        CHECK(comm_rtu_reserved_spans(&unassigned, 2000, cap, out, 2, &n) == COMM_OK);
        CHECK(n == 1 && out[0].kind == COMM_SPAN_RTU_DIRECTORY && out[0].first == 2000 && out[0].words == dir_words(cap));
    }
    CHECK(comm_rtu_reserved_spans(&unassigned, 0, 32, out, 2, &n) == COMM_OK && out[0].first == 0);   // address 0 is a valid base
}

static void directory_overflow_boundary(const comm_mapping_t *m) {
    comm_mapping_t unassigned = with_bank(m, -1, 10);
    comm_span_t out[2];
    size_t n = 0;
    const uint32_t cap = 32, words = dir_words(cap);
    const int32_t fits = static_cast<int32_t>(0xFFFF - words + 1);
    CHECK(comm_rtu_reserved_spans(&unassigned, fits, cap, out, 2, &n) == COMM_OK && out[0].first + out[0].words - 1 == 0xFFFF);
    CHECK(comm_rtu_reserved_spans(&unassigned, fits + 1, cap, out, 2, &n) == COMM_ERR_LAYOUT && n == 0);
    CHECK(comm_rtu_reserved_spans(&unassigned, 0xFFFF, cap, out, 2, &n) == COMM_ERR_LAYOUT);
    CHECK(comm_rtu_reserved_spans(&unassigned, 0xFFFF, 0, out, 2, &n) == COMM_ERR_SETTING);   // capacity 0 describes no registry
}

static void both_spans_sorted_and_disjoint(const comm_mapping_t *m) {
    comm_span_t out[2];
    size_t n = 0;
    const uint32_t cap = 32, words = dir_words(cap);
    CHECK(comm_rtu_reserved_spans(m, 5000, cap, out, 2, &n) == COMM_OK && n == 2);
    CHECK(out[0].kind == COMM_SPAN_RTU_LEGACY_BANK && out[0].first == 100 && out[1].kind == COMM_SPAN_RTU_DIRECTORY && out[1].first == 5000);
    comm_mapping_t high = with_bank(m, 9000, 10);                                  // directory below the bank: sorted by address
    CHECK(comm_rtu_reserved_spans(&high, 5000, cap, out, 2, &n) == COMM_OK && n == 2);
    CHECK(out[0].kind == COMM_SPAN_RTU_DIRECTORY && out[1].kind == COMM_SPAN_RTU_LEGACY_BANK);
    // Adjacent is fine, one register of overlap is not, on either side.
    CHECK(comm_rtu_reserved_spans(m, 111, cap, out, 2, &n) == COMM_OK && n == 2);                  // directly after the bank (100..110)
    CHECK(comm_rtu_reserved_spans(m, 110, cap, out, 2, &n) == COMM_ERR_LAYOUT);
    comm_mapping_t after = with_bank(m, 111 + static_cast<int32_t>(words), 10);                    // bank directly after a directory at 111
    CHECK(comm_rtu_reserved_spans(&after, 111, cap, out, 2, &n) == COMM_OK && n == 2);
    comm_mapping_t clash = with_bank(m, 111 + static_cast<int32_t>(words) - 1, 10);
    CHECK(comm_rtu_reserved_spans(&clash, 111, cap, out, 2, &n) == COMM_ERR_LAYOUT && n == 0);
    CHECK(comm_rtu_reserved_spans(m, 0, cap, out, 2, &n) == COMM_ERR_LAYOUT);                      // window 0..3375 swallows the bank
    CHECK(comm_rtu_reserved_spans(m, 100, cap, out, 2, &n) == COMM_ERR_LAYOUT);                    // same first register
}

static void invalid_arguments_and_small_buffers(const comm_mapping_t *m) {
    comm_span_t out[2];
    size_t n = 0;
    CHECK(comm_rtu_reserved_spans(nullptr, -1, 32, out, 2, &n) == COMM_ERR_NO_MAPPING);
    CHECK(comm_rtu_reserved_spans(m, -1, 32, nullptr, 2, &n) == COMM_ERR_SETTING);
    CHECK(comm_rtu_reserved_spans(m, -1, 32, out, 2, nullptr) == COMM_ERR_SETTING);
    CHECK(comm_rtu_reserved_spans(m, -2, 32, out, 2, &n) == COMM_ERR_SETTING);                    // only -1 means "off"
    CHECK(comm_rtu_reserved_spans(m, 0x10000, 32, out, 2, &n) == COMM_ERR_SETTING);
    n = 0;
    comm_span_t one[1];
    memset(one, 0xAB, sizeof one);
    CHECK(comm_rtu_reserved_spans(m, 5000, 32, one, 1, &n) == COMM_ERR_RANGE && n == 2);          // required count is reported
    CHECK(one[0].first == 0xABABABABu);                                                                  // nothing written on failure
    CHECK(comm_rtu_reserved_spans(m, 5000, 32, one, 0, &n) == COMM_ERR_RANGE && n == 2);          // sizing call
    CHECK(comm_rtu_reserved_spans(m, -1, 32, one, 1, &n) == COMM_OK && n == 1);
}

// The adapter enforces exactly this arithmetic at start(): the query is the single source of truth.
static void start_agrees_with_the_query(const comm_mapping_t *m) {
    gmr_t *reg = fx_registry(m);
    gmr_versions_t v{};
    CHECK(gmr_versions(reg, &v) == GMR_OK);
    const uint32_t cap = static_cast<uint32_t>(v.capacity), words = dir_words(cap);
    const int32_t candidates[] = {-1, 5000, static_cast<int32_t>(0xFFFF - words + 1), static_cast<int32_t>(0xFFFF - words + 2), 100, 0, 110};
    for (int32_t base : candidates) {
        comm_span_t out[2];
        size_t n = 0;
        const comm_error_t q = comm_rtu_reserved_spans(m, base, cap, out, 2, &n);
        CommunicationAdapter a;
        CHECK(a.set_rtu_directory_base(base) == COMM_OK);
        comm_config_t c = {COMM_TRANSPORT_MODBUS_RTU, m, 10000, reg};
        const comm_error_t s = a.start(c, 0);
        if (q == COMM_ERR_LAYOUT) CHECK(s == COMM_ERR_LAYOUT);
        else CHECK(q == COMM_OK && s == COMM_OK);
        a.stop(0);
    }
}

int run_rtu_spans_cases(const comm_mapping_t *m) {
    bad = 0;
    nothing_configured(m);
    legacy_only(m);
    directory_covers_the_whole_capacity(m);
    directory_overflow_boundary(m);
    both_spans_sorted_and_disjoint(m);
    invalid_arguments_and_small_buffers(m);
    start_agrees_with_the_query(m);
    return bad;
}
