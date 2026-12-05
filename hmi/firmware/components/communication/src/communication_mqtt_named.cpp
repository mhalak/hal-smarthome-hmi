#include "communication_mqtt_named.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace smarthome {
namespace detail {
namespace {

bool name_char_ok(char c) { return c != 0 && c != '/' && c != '+' && c != '#' && (unsigned char)c > 0x20 && (unsigned char)c < 0x7f; }
bool corr_ok(const char *c, size_t n)
{
    if (n < 1 || n > kCorrMax) return false;
    for (size_t i = 0; i < n; i++) {
        const char ch = c[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '-')) return false;
    }
    return true;
}

/* Reply helper: topic <prefix>/<entity>/<leaf>. A name that does not fit the topic buffer cannot be answered. */
bool make_topic(comm_mqtt_reply_t *r, const char *prefix, const char *name, const char *leaf)
{
    const int n = snprintf(r->topic, sizeof r->topic, "%s/%s/%s", prefix, name, leaf);
    return n > 0 && (size_t)n < sizeof r->topic;
}
/* Strict plain-decimal grammar shared by both directions: -?(0|[1-9][0-9]*)(.[0-9]+)?, at most
 * kValueMax characters, no '+', exponent, spaces, NaN or Inf. */
bool plain_decimal(const uint8_t *p, size_t n, bool *integral)
{
    if (n < 1 || n > kValueMax) return false;
    size_t i = 0;
    if (p[0] == '-') i++;
    if (i >= n) return false;
    if (p[i] == '0') {
        i++;
    } else if (p[i] >= '1' && p[i] <= '9') {
        while (i < n && p[i] >= '0' && p[i] <= '9') i++;
    } else {
        return false;
    }
    *integral = true;
    if (i < n && p[i] == '.') {
        i++;
        const size_t first = i;
        while (i < n && p[i] >= '0' && p[i] <= '9') i++;
        if (i == first) return false;
        *integral = false;
    }
    return i == n;
}

/* Canonical text of a valid value: the shortest plain decimal that parses back to exactly the same
 * value, at most kValueMax characters. A value with no such form (very large or very small magnitude,
 * NaN, Inf) is not representable in v1 and is "unavailable"; it is never rounded or mangled. */
bool format_value(const gmr_sample_t &s, char *out, size_t cap)
{
    if (cap <= kValueMax) return false;
    int n = -1;
    switch (s.type) {
    case GMR_BOOL: n = snprintf(out, cap, "%d", s.value.boolean ? 1 : 0); break;
    case GMR_I32: n = snprintf(out, cap, "%ld", (long)s.value.i32); break;
    case GMR_U32: n = snprintf(out, cap, "%lu", (unsigned long)s.value.u32); break;
    case GMR_F32:
    case GMR_F64: {
        const double v = s.type == GMR_F32 ? (double)s.value.f32 : s.value.f64;
        if (!isfinite(v)) return false;
        n = -1;
        for (int decimals = 0; decimals <= kValueMax; decimals++) {
            const int w = snprintf(out, cap, "%.*f", decimals, v);
            if (w <= 0 || w > kValueMax) break;                   /* only gets longer from here */
            const bool same = s.type == GMR_F32 ? strtof(out, nullptr) == s.value.f32 : strtod(out, nullptr) == v;
            if (same) { n = w; break; }
        }
        break;
    }
    default: return false;
    }
    if (n <= 0 || n > kValueMax) return false;
    bool integral;                                                /* the formatter output must pass the parser */
    return plain_decimal((const uint8_t *)out, (size_t)n, &integral);
}

/* Text -> typed sample, with the same grammar the formatter produces. Integers must be exact and in the
 * type's range; floats are the correctly rounded nearest value of the text (strtod/strtof), so the
 * formatter's output always parses back to the identical canonical sample. */
bool parse_value(gmr_type_t type, const uint8_t *p, size_t n, gmr_sample_t *out)
{
    bool integral;
    if (!plain_decimal(p, n, &integral)) return false;
    char text[kValueMax + 1];
    memcpy(text, p, n);
    text[n] = 0;
    memset(out, 0, sizeof *out);
    out->type = type;
    out->quality = GMR_VALID;
    switch (type) {
    case GMR_BOOL:
        if (n != 1 || (p[0] != '0' && p[0] != '1')) return false;
        out->value.boolean = (uint8_t)(p[0] - '0');
        return true;
    case GMR_I32: {
        if (!integral || n > 11) return false;
        const long long v = strtoll(text, nullptr, 10);
        if (v < -2147483648LL || v > 2147483647LL) return false;
        out->value.i32 = (int32_t)v;
        return true;
    }
    case GMR_U32: {
        if (!integral || text[0] == '-' || n > 10) return false;
        const unsigned long long v = strtoull(text, nullptr, 10);
        if (v > 4294967295ULL) return false;
        out->value.u32 = (uint32_t)v;
        return true;
    }
    case GMR_F32: {
        const float v = strtof(text, nullptr);
        if (!isfinite(v)) return false;
        out->value.f32 = v;
        return true;
    }
    case GMR_F64: {
        const double v = strtod(text, nullptr);
        if (!isfinite(v)) return false;
        out->value.f64 = v;
        return true;
    }
    default: return false;
    }
}

enum Err { kBadRequest, kUnknown, kDenied, kNotReady, kRange, kUnavailable, kBusy, kReplay, kRefused };
const char *err_name(Err e)
{
    switch (e) {
    case kBadRequest: return "bad_request";
    case kUnknown: return "unknown";
    case kDenied: return "denied";
    case kNotReady: return "not_ready";
    case kRange: return "range";
    case kUnavailable: return "unavailable";
    case kBusy: return "busy";
    case kReplay: return "replay";
    default: return "refused";
    }
}

}  // namespace

bool NamedMqtt::prefix_valid(const char *prefix)
{
    if (!prefix) return false;
    const size_t n = strlen(prefix);
    if (n < 1 || n > kNamedPrefixMax || prefix[0] == '/' || prefix[n - 1] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        const char c = prefix[i];
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || c == '/';
        if (!ok || (c == '/' && prefix[i + 1] == '/')) return false;
    }
    return true;
}

bool NamedMqtt::init(const char *prefix)
{
    prefix_[0] = 0;
    last_seq_ = 0;
    if (!prefix || !prefix[0]) return true;                 /* disabled */
    if (!prefix_valid(prefix)) return false;
    strcpy(prefix_, prefix);
    return true;
}

bool NamedMqtt::topic_under(const char *prefix, const char *topic)
{
    if (!prefix || !prefix[0] || !topic) return false;
    const size_t n = strlen(prefix);
    return strncmp(topic, prefix, n) == 0 && (topic[n] == 0 || topic[n] == '/');
}

namespace {
/* Strict unsigned decimal: 1..max_digits digits, no leading zero (except "0"), no sign, no overflow. */
bool parse_uint(const char *p, size_t n, size_t max_digits, uint64_t *out)
{
    if (n < 1 || n > max_digits || (n > 1 && p[0] == '0')) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (p[i] < '0' || p[i] > '9') return false;
        const uint64_t d = (uint64_t)(p[i] - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}
enum { kDirChunk = 24, kDirMaxTokens = 8 };
}  // namespace

bool NamedMqtt::directory(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, bool is_page, const uint8_t *payload,
                          size_t length, bool retained, comm_mqtt_reply_t *reply)
{
    diag.mqtt_named_requests++;
    if (retained) { diag.mqtt_named_retained++; return true; }
    if (length > 0 && !payload) { diag.mqtt_named_malformed++; return true; }
    if (length < 4 || memcmp(payload, "v1;", 3) != 0) { diag.mqtt_named_malformed++; return true; }
    /* Split "<id>;<a>;<b>..." into tokens. */
    const char *tok[kDirMaxTokens];
    size_t tok_len[kDirMaxTokens];
    int tokens = 0;
    const char *p = (const char *)payload + 3, *end = (const char *)payload + length;
    bool too_many = false;
    for (;;) {
        const char *semi = (const char *)memchr(p, ';', (size_t)(end - p));
        if (tokens == kDirMaxTokens) { too_many = true; break; }     /* a further token, however short */
        tok[tokens] = p;
        tok_len[tokens] = semi ? (size_t)(semi - p) : (size_t)(end - p);
        tokens++;
        if (!semi) break;
        p = semi + 1;
    }
    if (!corr_ok(tok[0], tok_len[0])) { diag.mqtt_named_malformed++; return true; }   /* no usable id: no reply */
    char corr[kCorrMax + 1];
    memcpy(corr, tok[0], tok_len[0]);
    corr[tok_len[0]] = 0;

    const char *leaf = is_page ? "rows" : "text";
    char reply_topic[COMM_MQTT_REPLY_TOPIC_MAX] = {};   /* the whole array is copied into the reply: no stale bytes */
    const int tn = snprintf(reply_topic, sizeof reply_topic, "%s/_dir/%s", prefix_, leaf);
    if (tn <= 0 || (size_t)tn >= sizeof reply_topic) { diag.mqtt_named_malformed++; return true; }
    auto answer = [&](const char *text, int n) {
        memcpy(reply->topic, reply_topic, sizeof reply->topic);
        if (n > 0 && (size_t)n < sizeof reply->payload) { memcpy(reply->payload, text, (size_t)n); reply->payload[n] = 0; reply->length = (uint16_t)n; }
        else reply->length = 0;
        return true;
    };
    auto fail = [&](Err e) {
        diag.mqtt_named_errors++;
        char text[COMM_MQTT_REPLY_PAYLOAD_MAX];
        const int n = snprintf(text, sizeof text, "v1;%s;err;%s", corr, err_name(e));
        return answer(text, n);
    };
    static_assert(3 + kCorrMax + 5 + 16 < COMM_MQTT_REPLY_PAYLOAD_MAX, "error reply must fit");
    if (too_many || tokens != (is_page ? 3 : 5)) return fail(kBadRequest);

    gmr_t *registry = core.registry();
    gmr_directory_row_t row;
    gmr_directory_page_t page;
    if (is_page) {
        /* tokens: id, after, revision */
        uint64_t after = 0, rev = 0;
        if (!parse_uint(tok[1], tok_len[1], 5, &after) || !parse_uint(tok[2], tok_len[2], 20, &rev)) return fail(kBadRequest);
        if (rev == 0 && after != 0) return fail(kBadRequest);                     /* a continuation names its revision */
        if (!registry) return fail(kUnavailable);
        const gmr_result_t r = gmr_directory_page(registry, GMR_TRANSPORT, "", GMR_PREFIX, (gmr_handle_t)after, rev ? &rev : nullptr,
                                                  now_ms, &row, 1, &page);
        if (r == GMR_CONFLICT) return fail(kBusy);
        if (r == GMR_BAD_ARGUMENT) return fail(kBadRequest);
        if (r != GMR_OK) return fail(kUnavailable);
        char text[COMM_MQTT_REPLY_PAYLOAD_MAX];
        int n;
        if (page.written == 0) {
            n = snprintf(text, sizeof text, "v1;%s;%llu;0;0;0;0;0;0;0;0", corr, (unsigned long long)page.revision);
        } else {
            const gmr_descriptor_t &d = row.descriptor;
            n = snprintf(text, sizeof text, "v1;%s;%llu;%u;%u;%u;%u;%u;%u;%u;%u", corr, (unsigned long long)page.revision,
                         (unsigned)d.handle, (unsigned)d.type, 1u | ((d.write_mask & GMR_TRANSPORT) ? 2u : 0u),
                         (unsigned)row.sample.quality, (unsigned)strnlen(d.name, sizeof d.name),
                         (unsigned)strnlen(d.display_name, sizeof d.display_name), (unsigned)strnlen(d.unit, sizeof d.unit),
                         page.has_more ? 1u : 0u);
        }
        /* 3 + 12 + 1 + 20 + 7 separators/digits... the worst case is below the buffer; a longer one is not sent. */
        if (n <= 0 || (size_t)n >= sizeof text) return fail(kUnavailable);
        diag.mqtt_named_ok++;
        return answer(text, n);
    }
    /* field: tokens: id, revision, handle, field, offset */
    uint64_t rev = 0, handle = 0, offset = 0;
    if (!parse_uint(tok[1], tok_len[1], 20, &rev) || !parse_uint(tok[2], tok_len[2], 5, &handle) || handle == 0 ||
        tok_len[3] != 1 || (tok[3][0] != 'n' && tok[3][0] != 'd' && tok[3][0] != 'u' && tok[3][0] != 'm') || !parse_uint(tok[4], tok_len[4], 3, &offset))
        return fail(kBadRequest);
    if (!registry) return fail(kUnavailable);
    gmr_versions_t v;
    if (gmr_versions(registry, &v) != GMR_OK) return fail(kUnavailable);
    if (handle > v.capacity) return fail(kUnknown);
    const gmr_result_t r = gmr_directory_page(registry, GMR_TRANSPORT, "", GMR_PREFIX, (gmr_handle_t)(handle - 1), &rev, now_ms, &row, 1, &page);
    if (r == GMR_CONFLICT) return fail(kBusy);
    if (r != GMR_OK) return fail(kUnavailable);
    if (page.written == 0 || row.descriptor.handle != handle) return fail(kUnknown);   /* unreadable or unused: nothing leaks */
    const gmr_descriptor_t &d = row.descriptor;
    /* 'm': the numeric metadata the RTU directory carries, as one plain string (same chunking and revision fence):
     * "<mapped>;<address>;<words>;<wire>;<order>;<decimals>;<max_age_ms>"; address and words are 0 when not mapped. */
    char meta[48];
    const char *text;
    size_t cap_len;
    if (tok[3][0] == 'm') {
        const int mn = snprintf(meta, sizeof meta, "%u;%u;%u;%u;%u;%u;%lu", d.modbus_mapped ? 1u : 0u, d.modbus_mapped ? (unsigned)d.modbus_address : 0u,
                                d.modbus_mapped ? (unsigned)d.modbus_words : 0u, (unsigned)d.wire_type, (unsigned)d.word_order,
                                (unsigned)d.decimals, (unsigned long)d.max_age_ms);
        if (mn <= 0 || (size_t)mn >= sizeof meta) return fail(kUnavailable);
        text = meta;
        cap_len = sizeof meta;
    } else {
        text = tok[3][0] == 'n' ? d.name : tok[3][0] == 'd' ? d.display_name : d.unit;
        cap_len = tok[3][0] == 'n' ? sizeof d.name : tok[3][0] == 'd' ? sizeof d.display_name : sizeof d.unit;
    }
    const size_t total = strnlen(text, cap_len);
    if (offset > total) return fail(kRange);
    const size_t chunk = total - offset < (size_t)kDirChunk ? total - offset : (size_t)kDirChunk;
    char out[COMM_MQTT_REPLY_PAYLOAD_MAX];
    const int n = snprintf(out, sizeof out, "v1;%s;%u;%c;%u;%u;", corr, (unsigned)handle, tok[3][0], (unsigned)offset, (unsigned)total);
    if (n <= 0 || (size_t)n + chunk >= sizeof out) return fail(kUnavailable);
    memcpy(out + n, text + offset, chunk);
    diag.mqtt_named_ok++;
    return answer(out, n + (int)chunk);
}

bool NamedMqtt::on_message(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                           const uint8_t *payload, size_t length, bool retained, comm_mqtt_reply_t *reply, bool *accepted)
{
    reply->length = 0;
    *accepted = false;
    if (!enabled() || !topic) return false;
    const size_t plen = strlen(prefix_);
    if (strncmp(topic, prefix_, plen) != 0 || topic[plen] != '/') return false;
    /* The directory topics (#71) are exact paths too. Any other leaf below _dir falls through to the entity
     * rules, so an entity that happens to be called "_dir" keeps its own set/read. */
    if (!strncmp(topic + plen + 1, "_dir/", 5)) {
        const char *leaf = topic + plen + 6;
        if (!strcmp(leaf, "page") || !strcmp(leaf, "field")) {
            *accepted = false;
            return directory(core, diag, now_ms, !strcmp(leaf, "page"), payload, length, retained, reply);
        }
    }
    /* Only an exact request path is ours: <prefix>/<entity>/set|read. Anything else is not claimed. */
    const char *entity = topic + plen + 1;
    const char *slash = strrchr(entity, '/');
    if (!slash || slash == entity) return false;
    const char *verb = slash + 1;
    const bool is_set = !strcmp(verb, "set");
    if (!is_set && strcmp(verb, "read")) return false;
    const size_t name_len = (size_t)(slash - entity);
    if (name_len >= GMR_NAME_CAP) return false;
    char name[GMR_NAME_CAP];
    memcpy(name, entity, name_len);
    name[name_len] = 0;
    for (size_t i = 0; i < name_len; i++)
        if (!name_char_ok(name[i])) return false;

    diag.mqtt_named_requests++;
    if (retained) { diag.mqtt_named_retained++; return true; }          /* a replayed request is never executed */
    if (length > 0 && !payload) { diag.mqtt_named_malformed++; return true; }

    /* "v1;<id>[;<value>]": a request without a usable id gets no reply. */
    if (length < 4 || memcmp(payload, "v1;", 3) != 0) { diag.mqtt_named_malformed++; return true; }
    const char *body = (const char *)payload + 3;
    const size_t rest = length - 3;
    const char *semi = (const char *)memchr(body, ';', rest);
    const size_t corr_len = semi ? (size_t)(semi - body) : rest;
    if (!corr_ok(body, corr_len)) { diag.mqtt_named_malformed++; return true; }
    char corr[kCorrMax + 1];
    memcpy(corr, body, corr_len);
    corr[corr_len] = 0;

    /* Both reply topics are checked now: if a reply cannot be sent, nothing is executed (an applied
     * write must always be acknowledgeable). The longest payloads (ok / error / a 40 character value)
     * fit the reply buffer by construction. */
    comm_mqtt_reply_t ack_probe, state_probe;
    if (!make_topic(&ack_probe, prefix_, name, "ack") || !make_topic(&state_probe, prefix_, name, "state")) {
        diag.mqtt_named_malformed++;
        return true;
    }
    static_assert(3 + kCorrMax + 1 + kValueMax < COMM_MQTT_REPLY_PAYLOAD_MAX, "state reply must fit");
    static_assert(3 + kCorrMax + 5 + 16 < COMM_MQTT_REPLY_PAYLOAD_MAX, "error reply must fit");

    auto fail = [&](Err e) {
        diag.mqtt_named_errors++;
        memcpy(reply->topic, ack_probe.topic, sizeof reply->topic);
        const int n = snprintf(reply->payload, sizeof reply->payload, "v1;%s;err;%s", corr, err_name(e));
        reply->length = n > 0 && (size_t)n < sizeof reply->payload ? (uint16_t)n : 0;
        return true;
    };
    const bool has_value = semi != nullptr;
    const uint8_t *vp = has_value ? (const uint8_t *)semi + 1 : nullptr;
    const size_t vlen = has_value ? rest - corr_len - 1 : 0;
    if (is_set != has_value || (has_value && vlen == 0)) return fail(kBadRequest);

    if (is_set) {
        /* The id of a set is a sequence number: digits only, no leading zero, strictly increasing over every
         * set since start. An id that is not greater than the last is a replay and changes nothing. There is no
         * window to evict from, so an old request can never become fresh again. */
        uint64_t seq = 0;
        if (corr_len > 15 || corr[0] < '1' || corr[0] > '9') return fail(kBadRequest);
        for (size_t i = 0; i < corr_len; i++) {
            if (corr[i] < '0' || corr[i] > '9') return fail(kBadRequest);
            seq = seq * 10 + (uint64_t)(corr[i] - '0');
        }
        if (seq <= last_seq_) { diag.mqtt_named_replays++; return fail(kReplay); }
        last_seq_ = seq;                                                 /* consumed by any well-formed, in-order set */
    }

    gmr_t *registry = core.registry();
    if (!registry) return fail(kUnavailable);
    gmr_versions_t v{};
    gmr_versions(registry, &v);                                          /* ONE revision for everything below */
    gmr_handle_t h = 0;
    gmr_result_t r = gmr_find(registry, GMR_TRANSPORT, name, &h);
    if (r == GMR_NOT_FOUND) return fail(kUnknown);
    if (r != GMR_OK) return fail(kDenied);
    gmr_descriptor_t d{};
    if (gmr_describe(registry, GMR_TRANSPORT, h, &d) != GMR_OK) return fail(kDenied);
    if (d.type == GMR_TEXT) return fail(kDenied);                        /* text is not part of v1 */

    if (!is_set) {
        gmr_sample_t smp{};
        r = gmr_read_batch_fenced(registry, GMR_TRANSPORT, &h, 1, now_ms, v.revision, &smp, nullptr);
        if (r == GMR_CONFLICT) return fail(kBusy);
        if (r == GMR_DENIED) return fail(kDenied);
        char text[kValueMax + 8];
        if (r != GMR_OK || smp.quality != GMR_VALID || !format_value(smp, text, sizeof text)) return fail(kUnavailable);
        memcpy(reply->topic, state_probe.topic, sizeof reply->topic);
        const int n = snprintf(reply->payload, sizeof reply->payload, "v1;%s;%s", corr, text);
        if (n <= 0 || (size_t)n >= sizeof reply->payload) return fail(kUnavailable);
        reply->length = (uint16_t)n;
        diag.mqtt_named_ok++;
        return true;
    }

    if (!(d.write_mask & GMR_TRANSPORT) || core.owns(h)) return fail(kDenied);   /* one producer path per entity */
    gmr_update_t u{};
    u.handle = h;
    if (!parse_value(d.type, vp, vlen, &u.sample)) return fail(kRange);
    u.sample.received_ms = now_ms;
    /* A write is vouched for only by a live session: no heartbeat, expiry or loss refuses it. */
    core.expire(now_ms);
    if (!core.source_alive()) return fail(kNotReady);
    r = gmr_write_batch_fenced(registry, GMR_TRANSPORT, &u, 1, v.revision);
    if (r == GMR_CONFLICT) return fail(kBusy);
    if (r == GMR_DENIED) return fail(kDenied);
    if (r == GMR_INVALID_VALUE || r == GMR_TYPE_MISMATCH) return fail(kRange);
    if (r != GMR_OK) {
        core.note_failure((int32_t)r);
        diag.updates_rejected++;
        return fail(kRefused);
    }
    core.note_mapped_written(h);
    diag.updates_accepted++;
    diag.mqtt_named_ok++;
    *accepted = true;
    memcpy(reply->topic, ack_probe.topic, sizeof reply->topic);
    const int n = snprintf(reply->payload, sizeof reply->payload, "v1;%s;ok", corr);
    reply->length = n > 0 && (size_t)n < sizeof reply->payload ? (uint16_t)n : 0;
    return true;
}

}  // namespace detail
}  // namespace smarthome
