#include "communication_wire.h"

#include <math.h>
#include <string.h>

namespace {

const double kPow10[] = {1, 10, 100, 1000, 10000, 100000, 1000000};

uint32_t join(const uint16_t *w, gmr_word_order_t order)
{
    return order == GMR_WORDS_LOW_FIRST ? ((uint32_t)w[1] << 16) | w[0] : ((uint32_t)w[0] << 16) | w[1];
}

void split(uint32_t u, gmr_word_order_t order, uint16_t *w)
{
    const uint16_t hi = (uint16_t)(u >> 16), lo = (uint16_t)u;
    w[order == GMR_WORDS_LOW_FIRST ? 1 : 0] = hi;
    w[order == GMR_WORDS_LOW_FIRST ? 0 : 1] = lo;
}

unsigned native_words(gmr_type_t t)
{
    switch (t) {
    case GMR_BOOL: return 1;
    case GMR_I32: case GMR_U32: case GMR_F32: return 2;
    case GMR_F64: return 4;
    default: return 0;
    }
}

unsigned wire_words(gmr_wire_t w)
{
    switch (w) {
    case GMR_WIRE_S16: case GMR_WIRE_U16: return 1;
    case GMR_WIRE_S32: case GMR_WIRE_U32: return 2;
    default: return 0;
    }
}

bool usable(const gmr_descriptor_t *d)
{
    if (!d || !d->modbus_mapped || d->decimals > 6) return false;
    const unsigned words = d->wire_type == GMR_WIRE_NATIVE ? native_words(d->type) : wire_words(d->wire_type);
    return words != 0 && d->modbus_words == words;
}

double as_double(const gmr_sample_t &s)
{
    switch (s.type) {
    case GMR_BOOL: return s.value.boolean;
    case GMR_I32: return s.value.i32;
    case GMR_U32: return s.value.u32;
    case GMR_F32: return s.value.f32;
    default: return s.value.f64;
    }
}

bool in_descriptor_range(const gmr_descriptor_t &d, double v)
{
    return !d.range_enabled || (v >= d.min && v <= d.max);
}

bool wire_bounds(gmr_wire_t w, double *lo, double *hi)
{
    switch (w) {
    case GMR_WIRE_S16: *lo = -32768.0; *hi = 32767.0; return true;
    case GMR_WIRE_U16: *lo = 0.0; *hi = 65535.0; return true;
    case GMR_WIRE_S32: *lo = -2147483648.0; *hi = 2147483647.0; return true;
    case GMR_WIRE_U32: *lo = 0.0; *hi = 4294967295.0; return true;
    default: return false;
    }
}

int64_t raw_of(gmr_wire_t w, const uint16_t *words, gmr_word_order_t order)
{
    switch (w) {
    case GMR_WIRE_S16: return (int16_t)words[0];
    case GMR_WIRE_U16: return words[0];
    case GMR_WIRE_S32: return (int32_t)join(words, order);
    default: return (int64_t)join(words, order);
    }
}

}  // namespace

extern "C" {

comm_wire_result_t comm_wire_decode(const gmr_descriptor_t *d, const uint16_t *words, gmr_sample_t *out)
{
    if (!words || !out || !usable(d)) return COMM_WIRE_BAD_ARGUMENT;
    gmr_sample_t s;
    memset(&s, 0, sizeof s);
    s.type = d->type;
    s.quality = GMR_VALID;
    double v;
    if (d->wire_type == GMR_WIRE_NATIVE) {
        switch (d->type) {
        case GMR_BOOL:
            if (words[0] > 1) return COMM_WIRE_NOT_REPRESENTABLE;
            s.value.boolean = (uint8_t)words[0];
            v = words[0];
            break;
        case GMR_I32: s.value.i32 = (int32_t)join(words, d->word_order); v = s.value.i32; break;
        case GMR_U32: s.value.u32 = join(words, d->word_order); v = s.value.u32; break;
        case GMR_F32: {
            const uint32_t bits = join(words, d->word_order);
            memcpy(&s.value.f32, &bits, sizeof bits);
            v = s.value.f32;
            if (!isfinite(v)) return COMM_WIRE_NOT_REPRESENTABLE;
            break;
        }
        default: {                                  /* F64: four words, highest word first */
            uint64_t bits = 0;
            for (int i = 0; i < 4; i++) bits = (bits << 16) | words[i];
            memcpy(&s.value.f64, &bits, sizeof bits);
            v = s.value.f64;
            if (!isfinite(v)) return COMM_WIRE_NOT_REPRESENTABLE;
            break;
        }
        }
    } else {
        v = (double)raw_of(d->wire_type, words, d->word_order) / kPow10[d->decimals];   /* division by 10^n is correctly rounded */
        switch (d->type) {
        case GMR_I32:
            if (!(v >= -2147483648.0 && v <= 2147483647.0)) return COMM_WIRE_OUT_OF_RANGE;
            s.value.i32 = (int32_t)v;
            break;
        case GMR_U32:
            if (!(v >= 0.0 && v <= 4294967295.0)) return COMM_WIRE_OUT_OF_RANGE;
            s.value.u32 = (uint32_t)v;
            break;
        case GMR_F32: s.value.f32 = (float)v; v = s.value.f32; break;
        default: s.value.f64 = v; break;
        }
    }
    if (d->type != GMR_BOOL && !in_descriptor_range(*d, v)) return COMM_WIRE_OUT_OF_RANGE;
    /* Checked round trip in the canonical representation: what the words say must be exactly what
     * the canonical value says (a raw 16777217 cannot live in a float, so it is refused). */
    uint16_t again[4];
    if (comm_wire_encode(d, &s, again) != COMM_WIRE_OK || memcmp(again, words, d->modbus_words * sizeof(uint16_t)) != 0)
        return COMM_WIRE_NOT_REPRESENTABLE;
    *out = s;
    return COMM_WIRE_OK;
}

comm_wire_result_t comm_wire_encode(const gmr_descriptor_t *d, const gmr_sample_t *s, uint16_t *words)
{
    if (!s || !words || !usable(d) || s->quality != GMR_VALID || s->type != d->type) return COMM_WIRE_BAD_ARGUMENT;
    const double v = as_double(*s);
    if (!isfinite(v)) return COMM_WIRE_NOT_REPRESENTABLE;
    if (d->type == GMR_BOOL) {
        if (s->value.boolean > 1) return COMM_WIRE_NOT_REPRESENTABLE;
    } else if (!in_descriptor_range(*d, v)) {
        return COMM_WIRE_OUT_OF_RANGE;
    }
    uint16_t out[4] = {0, 0, 0, 0};
    if (d->wire_type == GMR_WIRE_NATIVE) {
        switch (d->type) {
        case GMR_BOOL: out[0] = s->value.boolean; break;
        case GMR_I32: split((uint32_t)s->value.i32, d->word_order, out); break;
        case GMR_U32: split(s->value.u32, d->word_order, out); break;
        case GMR_F32: {
            uint32_t bits;
            memcpy(&bits, &s->value.f32, sizeof bits);
            split(bits, d->word_order, out);
            break;
        }
        default: {
            uint64_t bits;
            memcpy(&bits, &s->value.f64, sizeof bits);
            for (int i = 0; i < 4; i++) out[i] = (uint16_t)(bits >> (48 - 16 * i));
            break;
        }
        }
    } else {
        double lo, hi;
        wire_bounds(d->wire_type, &lo, &hi);
        const double scaled = nearbyint(v * kPow10[d->decimals]);
        if (!(scaled >= lo && scaled <= hi)) return COMM_WIRE_NOT_REPRESENTABLE;
        const int64_t raw = (int64_t)scaled;
        const double back = (double)raw / kPow10[d->decimals];
        const bool exact = d->type == GMR_F32 ? (float)back == s->value.f32 : back == v;
        if (!exact) return COMM_WIRE_NOT_REPRESENTABLE;       /* finer than the wire can carry: never rounded */
        if (d->wire_type == GMR_WIRE_S16 || d->wire_type == GMR_WIRE_U16) out[0] = (uint16_t)raw;
        else split((uint32_t)raw, d->word_order, out);
    }
    memcpy(words, out, d->modbus_words * sizeof(uint16_t));
    return COMM_WIRE_OK;
}

}  // extern "C"
