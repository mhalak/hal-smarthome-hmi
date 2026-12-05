// Wire codec (#54 B): words <-> canonical GMR samples, exact or rejected, never guessed.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "communication_wire.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL wire_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

static gmr_descriptor_t desc(gmr_type_t type, uint16_t words, gmr_wire_t wire = GMR_WIRE_NATIVE,
                             gmr_word_order_t order = GMR_WORDS_HIGH_FIRST, uint8_t decimals = 0) {
    gmr_descriptor_t d{};
    d.type = type; d.modbus_mapped = true; d.modbus_address = 100; d.modbus_words = words;
    d.wire_type = wire; d.word_order = order; d.decimals = decimals;
    d.read_mask = GMR_TRANSPORT; d.write_mask = GMR_TRANSPORT;
    return d;
}
static gmr_sample_t sample(gmr_type_t type, double v) {
    gmr_sample_t s{};
    s.type = type; s.quality = GMR_VALID;
    if (type == GMR_BOOL) s.value.boolean = v != 0.0;
    else if (type == GMR_I32) s.value.i32 = (int32_t)v;
    else if (type == GMR_U32) s.value.u32 = (uint32_t)v;
    else if (type == GMR_F32) s.value.f32 = (float)v;
    else s.value.f64 = v;
    return s;
}
static double num(const gmr_sample_t &s) {
    switch (s.type) {
    case GMR_BOOL: return s.value.boolean;
    case GMR_I32: return s.value.i32;
    case GMR_U32: return s.value.u32;
    case GMR_F32: return s.value.f32;
    default: return s.value.f64;
    }
}
// decode(words) == v, and encode(v) gives the same words back
static bool round_trip(const gmr_descriptor_t &d, const uint16_t *w, double v) {
    gmr_sample_t s{};
    if (comm_wire_decode(&d, w, &s) != COMM_WIRE_OK || s.type != d.type || s.quality != GMR_VALID || num(s) != v) return false;
    uint16_t out[4] = {0xDEAD, 0xDEAD, 0xDEAD, 0xDEAD};
    if (comm_wire_encode(&d, &s, out) != COMM_WIRE_OK) return false;
    return std::memcmp(out, w, d.modbus_words * sizeof(uint16_t)) == 0;
}

static void integers_and_scaling() {
    const gmr_descriptor_t s16 = desc(GMR_F64, 1, GMR_WIRE_S16), u16 = desc(GMR_F64, 1, GMR_WIRE_U16);
    { const uint16_t w[] = {0};      CHECK(round_trip(s16, w, 0.0)); }          // a true zero is a value
    { const uint16_t w[] = {0x7FFF}; CHECK(round_trip(s16, w, 32767.0)); }
    { const uint16_t w[] = {0x8000}; CHECK(round_trip(s16, w, -32768.0)); }
    { const uint16_t w[] = {0xFFFF}; CHECK(round_trip(s16, w, -1.0) && round_trip(u16, w, 65535.0)); }
    const gmr_descriptor_t s32h = desc(GMR_F64, 2, GMR_WIRE_S32), s32l = desc(GMR_F64, 2, GMR_WIRE_S32, GMR_WORDS_LOW_FIRST);
    { const uint16_t w[] = {0xFFFF, 0xFFFE}; CHECK(round_trip(s32h, w, -2.0)); }          // high word first
    { const uint16_t w[] = {0xFFFE, 0xFFFF}; CHECK(round_trip(s32l, w, -2.0)); }          // low word first
    { const uint16_t w[] = {0x0001, 0x0002}; CHECK(round_trip(s32h, w, 65538.0)); CHECK(round_trip(s32l, w, 131073.0)); }
    { const uint16_t w[] = {0x8000, 0x0000}; CHECK(round_trip(s32h, w, -2147483648.0)); }
    { const uint16_t w[] = {0x7FFF, 0xFFFF}; CHECK(round_trip(s32h, w, 2147483647.0)); }
    const gmr_descriptor_t u32h = desc(GMR_U32, 2, GMR_WIRE_U32);
    { const uint16_t w[] = {0xFFFF, 0xFFFF}; CHECK(round_trip(u32h, w, 4294967295.0)); }
    // scaling: canonical = raw / 10^decimals, exact or rejected
    const gmr_descriptor_t dec2 = desc(GMR_F64, 2, GMR_WIRE_S32, GMR_WORDS_HIGH_FIRST, 2);
    { const uint16_t w[] = {0x0000, 12345}; CHECK(round_trip(dec2, w, 123.45)); }
    { const uint16_t w[] = {0xFFFF, 0xFFFF}; CHECK(round_trip(dec2, w, -0.01)); }
    { const uint16_t w[] = {0x0000, 0x0000}; CHECK(round_trip(dec2, w, 0.0)); }
    gmr_sample_t s = sample(GMR_F64, 123.456);
    uint16_t out[4] = {7, 7, 7, 7};
    CHECK(comm_wire_encode(&dec2, &s, out) == COMM_WIRE_NOT_REPRESENTABLE && out[0] == 7 && out[1] == 7);   // finer than the wire: refused, nothing written
    s = sample(GMR_F64, 1e30);
    CHECK(comm_wire_encode(&dec2, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, 21474836.48);                                                                         // one past the S32 range at 2 decimals
    CHECK(comm_wire_encode(&dec2, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, 70000.0);
    CHECK(comm_wire_encode(&u16, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, -1.0);
    CHECK(comm_wire_encode(&u16, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, 1.5);
    CHECK(comm_wire_encode(&s16, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);                                  // no rounding of a fraction
    s = sample(GMR_F64, NAN);
    CHECK(comm_wire_encode(&s16, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, INFINITY);
    CHECK(comm_wire_encode(&s16, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    // integer canonical types
    const gmr_descriptor_t i32 = desc(GMR_I32, 2, GMR_WIRE_S32);
    { const uint16_t w[] = {0xFFFF, 0xFFFF}; CHECK(round_trip(i32, w, -1.0)); }
    const gmr_descriptor_t u32_from_s32 = desc(GMR_U32, 2, GMR_WIRE_S32);
    { const uint16_t w[] = {0xFFFF, 0xFFFF}; gmr_sample_t x{}; CHECK(comm_wire_decode(&u32_from_s32, w, &x) == COMM_WIRE_OUT_OF_RANGE); }   // -1 cannot be an unsigned canonical value
}

static void float_canonical_and_round_trip() {
    // Exact-or-reject is a checked round trip in the canonical representation: a float cannot hold every 32-bit raw value.
    const gmr_descriptor_t f32s = desc(GMR_F32, 2, GMR_WIRE_S32);
    { const uint16_t w[] = {0x0100, 0x0000}; CHECK(round_trip(f32s, w, 16777216.0)); }                       // 2^24 is exact in a float
    { const uint16_t w[] = {0x0100, 0x0001}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f32s, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }   // 2^24 + 1 is not
    { const uint16_t w[] = {0xFEFF, 0xFFFF}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f32s, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }   // -(2^24 + 1)
    const gmr_descriptor_t f32d = desc(GMR_F32, 2, GMR_WIRE_S32, GMR_WORDS_HIGH_FIRST, 1);
    { const uint16_t w[] = {0x0000, 0x0001}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f32d, w, &s) == COMM_WIRE_OK && s.value.f32 == 0.1f); }   // 0.1 is a float's nearest, not a failure
    { gmr_sample_t s = sample(GMR_F32, 0.1); uint16_t out[4] = {0, 0, 0, 0}; CHECK(comm_wire_encode(&f32d, &s, out) == COMM_WIRE_OK && out[0] == 0 && out[1] == 1); }
    { gmr_sample_t s = sample(GMR_F32, 0.15); uint16_t out[4] = {7, 7, 7, 7}; CHECK(comm_wire_encode(&f32d, &s, out) == COMM_WIRE_NOT_REPRESENTABLE && out[0] == 7); }
    { gmr_sample_t s = sample(GMR_F32, 3.0e10); uint16_t out[4] = {7, 7, 7, 7}; CHECK(comm_wire_encode(&f32d, &s, out) == COMM_WIRE_NOT_REPRESENTABLE && out[0] == 7); }   // overflow
    // overflow and sign at the integer edges
    const gmr_descriptor_t u32 = desc(GMR_F64, 2, GMR_WIRE_U32);
    gmr_sample_t s = sample(GMR_F64, 4294967296.0); uint16_t out[4] = {7, 7, 7, 7};
    CHECK(comm_wire_encode(&u32, &s, out) == COMM_WIRE_NOT_REPRESENTABLE);
    s = sample(GMR_F64, 4294967295.0);
    CHECK(comm_wire_encode(&u32, &s, out) == COMM_WIRE_OK && out[0] == 0xFFFF && out[1] == 0xFFFF);
    s = sample(GMR_F64, -0.0);                                                                             // negative zero is zero
    CHECK(comm_wire_encode(&u32, &s, out) == COMM_WIRE_OK && out[0] == 0 && out[1] == 0);
    // every decimals setting round trips a scaled value
    for (uint8_t dec = 0; dec <= 6; dec++) {
        const gmr_descriptor_t d = desc(GMR_F64, 2, GMR_WIRE_S32, GMR_WORDS_HIGH_FIRST, dec);
        const uint16_t w[] = {0xFFFF, 0xFFD6};                                                             // raw -42
        static const double p10[] = {1, 10, 100, 1000, 10000, 100000, 1000000};
        CHECK(round_trip(d, w, -42.0 / p10[dec]));                                                         // one correctly rounded division
    }
}

static void native_types() {
    const gmr_descriptor_t b = desc(GMR_BOOL, 1);
    { const uint16_t w[] = {0}; CHECK(round_trip(b, w, 0.0)); }
    { const uint16_t w[] = {1}; CHECK(round_trip(b, w, 1.0)); }
    { const uint16_t w[] = {2}; gmr_sample_t s{}; CHECK(comm_wire_decode(&b, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }   // not a boolean
    const gmr_descriptor_t i32h = desc(GMR_I32, 2), i32l = desc(GMR_I32, 2, GMR_WIRE_NATIVE, GMR_WORDS_LOW_FIRST);
    { const uint16_t w[] = {0x8000, 0x0000}; CHECK(round_trip(i32h, w, -2147483648.0)); CHECK(round_trip(i32l, w, 32768.0)); }
    const gmr_descriptor_t f32h = desc(GMR_F32, 2), f32l = desc(GMR_F32, 2, GMR_WIRE_NATIVE, GMR_WORDS_LOW_FIRST);
    { const uint16_t w[] = {0x3FC0, 0x0000}; CHECK(round_trip(f32h, w, 1.5)); }          // 1.5f = 0x3FC00000
    { const uint16_t w[] = {0x0000, 0x3FC0}; CHECK(round_trip(f32l, w, 1.5)); }
    { const uint16_t w[] = {0x7FC0, 0x0000}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f32h, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }   // NaN
    { const uint16_t w[] = {0x7F80, 0x0000}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f32h, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }   // inf
    const gmr_descriptor_t f64 = desc(GMR_F64, 4);
    { const uint16_t w[] = {0x3FF0, 0, 0, 0}; CHECK(round_trip(f64, w, 1.0)); }          // 1.0 = 0x3FF0000000000000, highest word first
    { const uint16_t w[] = {0x0000, 0, 0, 0}; CHECK(round_trip(f64, w, 0.0)); }
    { const uint16_t w[] = {0x400C, 0x0000, 0x0000, 0x0000}; CHECK(round_trip(f64, w, 3.5)); }
    { const uint16_t w[] = {0x7FF8, 0, 0, 0}; gmr_sample_t s{}; CHECK(comm_wire_decode(&f64, w, &s) == COMM_WIRE_NOT_REPRESENTABLE); }
    gmr_sample_t s = sample(GMR_F64, NAN);
    uint16_t out[4] = {9, 9, 9, 9};
    CHECK(comm_wire_encode(&f64, &s, out) == COMM_WIRE_NOT_REPRESENTABLE && out[0] == 9);
}

static void range_and_arguments() {
    gmr_descriptor_t d = desc(GMR_F64, 2, GMR_WIRE_S32);
    d.range_enabled = true; d.min = -100.0; d.max = 100.0;
    { const uint16_t w[] = {0x0000, 100}; gmr_sample_t s{}; CHECK(comm_wire_decode(&d, w, &s) == COMM_WIRE_OK && num(s) == 100.0); }     // the boundary is inside
    { const uint16_t w[] = {0x0000, 101}; gmr_sample_t s{}; CHECK(comm_wire_decode(&d, w, &s) == COMM_WIRE_OUT_OF_RANGE); }
    { const uint16_t w[] = {0xFFFF, 0xFF9B}; gmr_sample_t s{}; CHECK(comm_wire_decode(&d, w, &s) == COMM_WIRE_OUT_OF_RANGE); }   // -101
    uint16_t out[4] = {5, 5, 5, 5};
    gmr_sample_t s = sample(GMR_F64, 100.0);
    CHECK(comm_wire_encode(&d, &s, out) == COMM_WIRE_OK && out[0] == 0 && out[1] == 100);
    s = sample(GMR_F64, 100.5);
    out[0] = out[1] = 5;
    CHECK(comm_wire_encode(&d, &s, out) == COMM_WIRE_NOT_REPRESENTABLE || comm_wire_encode(&d, &s, out) == COMM_WIRE_OUT_OF_RANGE);
    s = sample(GMR_F64, 101.0);
    out[0] = out[1] = 5;
    CHECK(comm_wire_encode(&d, &s, out) == COMM_WIRE_OUT_OF_RANGE && out[0] == 5 && out[1] == 5);
    // bad arguments and non-valid samples never encode
    s = sample(GMR_F64, 1.0);
    CHECK(comm_wire_encode(nullptr, &s, out) == COMM_WIRE_BAD_ARGUMENT && comm_wire_encode(&d, nullptr, out) == COMM_WIRE_BAD_ARGUMENT);
    CHECK(comm_wire_encode(&d, &s, nullptr) == COMM_WIRE_BAD_ARGUMENT);
    gmr_sample_t x{};
    const uint16_t w[] = {0, 0};
    CHECK(comm_wire_decode(nullptr, w, &x) == COMM_WIRE_BAD_ARGUMENT && comm_wire_decode(&d, nullptr, &x) == COMM_WIRE_BAD_ARGUMENT);
    CHECK(comm_wire_decode(&d, w, nullptr) == COMM_WIRE_BAD_ARGUMENT);
    s.quality = GMR_STALE;
    CHECK(comm_wire_encode(&d, &s, out) == COMM_WIRE_BAD_ARGUMENT);
    s.quality = GMR_VALID; s.type = GMR_I32;                                                                // type must match the descriptor
    CHECK(comm_wire_encode(&d, &s, out) == COMM_WIRE_BAD_ARGUMENT);
    gmr_descriptor_t unmapped = desc(GMR_F64, 2, GMR_WIRE_S32); unmapped.modbus_mapped = false; unmapped.modbus_words = 0;
    s = sample(GMR_F64, 1.0);
    CHECK(comm_wire_encode(&unmapped, &s, out) == COMM_WIRE_BAD_ARGUMENT && comm_wire_decode(&unmapped, w, &x) == COMM_WIRE_BAD_ARGUMENT);
    gmr_descriptor_t narrow = desc(GMR_F64, 1, GMR_WIRE_S32);                                               // the span must match the wire width
    CHECK(comm_wire_decode(&narrow, w, &x) == COMM_WIRE_BAD_ARGUMENT && comm_wire_encode(&narrow, &s, out) == COMM_WIRE_BAD_ARGUMENT);
    gmr_descriptor_t wide = desc(GMR_F64, 4, GMR_WIRE_S32);
    CHECK(comm_wire_decode(&wide, w, &x) == COMM_WIRE_BAD_ARGUMENT);
    gmr_descriptor_t text = desc(GMR_TEXT, 1);
    CHECK(comm_wire_decode(&text, w, &x) == COMM_WIRE_BAD_ARGUMENT);
}

int run_wire_cases(const comm_mapping_t *) {
    bad = 0;
    integers_and_scaling();
    float_canonical_and_round_trip();
    native_types();
    range_and_arguments();
    return bad;
}
