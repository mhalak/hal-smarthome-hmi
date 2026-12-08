#include "communication_mqtt.h"

#include <math.h>
#include <string.h>

namespace smarthome {
namespace detail {
enum { kMaxDigits = 15 };

/* Grammar: -?digits[.digits]. No sign "+", exponent, spaces, "inf" or "nan". */
bool parse_decimal(const uint8_t *p, size_t n, bool *negative, int64_t *mantissa, int *fraction)
{
    size_t i = 0;
    *negative = n > 0 && p[0] == '-';
    if (*negative) i++;
    int64_t m = 0;
    int digits = 0, frac = 0;
    bool seen_point = false, digit_after_point = false;
    for (; i < n; i++) {
        if (p[i] == '.' && !seen_point && digits > 0) { seen_point = true; continue; }
        if (p[i] < '0' || p[i] > '9') return false;
        if (++digits > kMaxDigits) return false;
        m = m * 10 + (p[i] - '0');
        if (seen_point) { frac++; digit_after_point = true; }
    }
    if (digits == 0 || (seen_point && !digit_after_point)) return false;
    *mantissa = m;
    *fraction = frac;
    return true;
}

namespace {

/* Rescale to the mapping's decimals without ever rounding: a value finer than the
 * mapping can express is invalid, not truncated. */
bool to_raw(const comm_signal_def_t &d, bool negative, int64_t m, int frac, int64_t *raw)
{
    while (frac > d.decimals) {
        if (m % 10 != 0) return false;
        m /= 10;
        frac--;
    }
    while (frac < d.decimals) {
        if (m > 5000000000LL) return false;      /* beyond any 32-bit type; also avoids overflow */
        m *= 10;
        frac++;
    }
    *raw = negative ? -m : m;
    return true;
}

bool is_null(const uint8_t *p, size_t n) { return n == 0 || (n == 4 && !memcmp(p, "null", 4)); }

}  // namespace

void MqttBackend::init(const comm_mapping_t *mapping, const char *named_prefix)
{
    map_ = mapping;
    named_.init(named_prefix);                          /* the prefix was validated when it was set */
    last_heartbeat_ = 0;
    heartbeat_known_ = false;
}

bool MqttBackend::on_message(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                             const uint8_t *payload, size_t length, bool retained, comm_mqtt_reply_t *reply)
{
    reply->length = 0;
    bool accepted_named = false;
    if (named_.on_message(core, diag, now_ms, topic, payload, length, retained, reply, &accepted_named)) {
        /* Handled entirely by the named operations: any write went to the registry itself. */
        diag.mqtt_messages++;
        return accepted_named;
    }
    const uint32_t accepted_before = diag.updates_accepted;
    const bool accepted = dispatch(core, diag, now_ms, topic, payload, length, retained);
    if (core.flush(now_ms)) return accepted;
    /* The registry refused the batch: the message is not accepted, whatever it contained. */
    diag.updates_accepted = accepted_before;
    diag.updates_rejected++;
    return false;
}

bool MqttBackend::dispatch(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                           const uint8_t *payload, size_t length, bool retained)
{
    diag.mqtt_messages++;
    if (retained) { diag.mqtt_retained_ignored++; return false; }
    if (!topic) { diag.mqtt_unknown_topic++; return false; }
    if (length > 0 && !payload) {                     /* a length without bytes is a driver bug: treat as bad data */
        payload = (const uint8_t *)"!";
        length = 1;
    }

    if (map_->mqtt_heartbeat_topic && !strcmp(topic, map_->mqtt_heartbeat_topic)) {
        bool neg; int64_t counter; int frac;
        if (!parse_decimal(payload, length, &neg, &counter, &frac) || neg || frac != 0) {
            diag.mqtt_bad_payload++;
            diag.updates_rejected++;
            return false;
        }
        if (!heartbeat_known_ || (uint64_t)counter != last_heartbeat_) {
            heartbeat_known_ = true;
            last_heartbeat_ = (uint64_t)counter;
            core.heartbeat(now_ms);
            diag.heartbeats++;
        } else {
            diag.heartbeat_repeats++;
        }
        return true;
    }

    for (int i = 0; i < core.count(); i++) {
        const comm_signal_def_t &d = core.def(i);
        if (!d.mqtt_topic || strcmp(topic, d.mqtt_topic)) continue;
        /* Without a heartbeat topic (live telemetry only), any non-retained message on a telemetry
         * topic, including null or a bad value, proves the source alive. */
        if (!map_->mqtt_heartbeat_topic || !map_->mqtt_heartbeat_topic[0]) core.heartbeat(now_ms);
        if (is_null(payload, length)) {
            core.report(i, COMM_STATE_MISSING, 0.0, now_ms);
            diag.updates_accepted++;
            return true;
        }
        bool neg; int64_t m, raw; int frac;
        if (!parse_decimal(payload, length, &neg, &m, &frac) || !to_raw(d, neg, m, frac, &raw)) {
            /* Not a number, or finer than the mapping allows: invalid, never guessed or rounded. */
            core.report(i, COMM_STATE_INVALID, 0.0, now_ms);
            diag.mqtt_bad_payload++;
            diag.updates_rejected++;
            return false;
        }
        double v;
        const comm_signal_state_t st = decode_raw(d, raw, &v);   /* out of range is reported as invalid */
        core.report(i, st, v, now_ms);
        diag.updates_accepted++;
        return true;
    }
    diag.mqtt_unknown_topic++;
    return false;
}

}  // namespace detail
}  // namespace smarthome
