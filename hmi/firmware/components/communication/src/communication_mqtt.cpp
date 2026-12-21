#include "communication_mqtt.h"
#include "communication_water.h"
#include "communication_presence.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "communication_gmr.h"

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

/* Message field -> canonical signal id, in energy_update_field_t order. */
const char *const kEnergySignal[ENERGY_UPDATE_FIELD_COUNT] = {
    "pv_power", "grid_power", "house_power", "l1_current", "l2_current", "l3_current",
    "l1_power", "l2_power", "l3_power", "pv_today_energy", "house_today_energy",
    "tariff_high_energy", "tariff_low_energy", "battery_power", "battery_soc"};

void MqttBackend::init(const comm_mapping_t *mapping, const char *named_prefix)
{
    map_ = mapping;
    for (int f = 0; f < ENERGY_UPDATE_FIELD_COUNT; f++) {
        energy_index_[f] = -1;
        for (int i = 0; mapping && i < mapping->signal_count; i++)
            if (!strcmp(mapping->signals[i].id, kEnergySignal[f])) energy_index_[f] = (int8_t)i;
    }
    consumers_bound_ = false;
    named_.init(named_prefix);                          /* the prefix was validated when it was set */
    last_heartbeat_ = 0;
    heartbeat_known_ = false;
}

void MqttBackend::bind_consumers(Core &core, uint64_t now_ms)
{
    static_assert(2 * (int)COMM_GMR_CONSUMER_SLOTS <= (int)kMaxExtras, "consumer slots fit the extras");
    static_assert((int)COMM_GMR_CONSUMER_SLOTS == (int)ENERGY_UPDATE_MAX_CONSUMERS, "one slot per list entry");
    consumers_bound_ = false;
    if (!map_ || !map_->mqtt_energy_topic || !core.registry()) return;
    gmr_handle_t handles[2 * COMM_GMR_CONSUMER_SLOTS];
    gmr_type_t types[2 * COMM_GMR_CONSUMER_SLOTS];
    for (int k = 0; k < COMM_GMR_CONSUMER_SLOTS; k++)
        for (int power = 0; power < 2; power++) {
            char name[GMR_NAME_CAP];
            snprintf(name, sizeof name, "energy.consumer_%d_%s", k + 1, power ? "power" : "name");
            const int i = 2 * k + power;
            types[i] = power ? GMR_F64 : GMR_TEXT;
            if (gmr_find(core.registry(), GMR_TRANSPORT, name, &handles[i]) != GMR_OK) return;
        }
    consumers_bound_ = core.bind_extras(handles, types, 2 * COMM_GMR_CONSUMER_SLOTS, now_ms);
}

bool MqttBackend::on_message(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                             const uint8_t *payload, size_t length, bool retained, comm_mqtt_reply_t *reply)
{
    reply->length = 0;
#if HMI_PRESENCE_LIVE
    // Never refresh Energy connectivity or generate a named-operation reply.
    if (HMI_DISPLAY_AREA[0] && topic && !strcmp(topic, PRESENCE_TOPIC)) {
        diag.mqtt_messages++;
        if (retained) {
            gmr_presence_invalidate();
            diag.mqtt_retained_ignored++;
            return false;
        }
        PresenceValue value;
        if (!presence_parse(payload, length, &energy_scratch_, &value)) {
            gmr_presence_invalidate();
            diag.mqtt_bad_payload++;
            diag.updates_rejected++;
            return false;
        }
        if (value == PresenceValue::Unknown) gmr_presence_invalidate();
        else gmr_presence_store(value == PresenceValue::Occupied, now_ms);
        diag.updates_accepted++;
        return true;
    }
#endif
    bool accepted_named = false;
    if (named_.on_message(core, diag, now_ms, topic, payload, length, retained, reply, &accepted_named)) {
        /* Handled entirely by the named operations: any write went to the registry itself. */
        diag.mqtt_messages++;
        return accepted_named;
    }
#if HMI_WATER_LIVE
    // Independent source. Never feed an Energy heartbeat or stage a named reply.
    if(topic && !strcmp(topic,WATER_TOPIC)){
        diag.mqtt_messages++;
        if(retained){diag.mqtt_retained_ignored++;return false;}
        gmr_water_t w{};
        const bool ok=water_parse(payload,length,&energy_scratch_,&w);
        gmr_water_store(ok?&w:nullptr,now_ms);
        if(ok)diag.updates_accepted++;
        else {diag.mqtt_bad_payload++;diag.updates_rejected++;}
        return ok;
    }
#endif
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

    if (map_->mqtt_energy_topic && !strcmp(topic, map_->mqtt_energy_topic))
        return energy_update(core, diag, now_ms, payload, length);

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

bool MqttBackend::energy_update(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint8_t *payload,
                                size_t length)
{
    /* Any live message on the topic, even a rejected one, shows the source is there. */
    core.heartbeat(now_ms);
    diag.heartbeats++;
    const bool accepted = energy_update_parse(payload, length, &energy_scratch_, &energy_);
    for (int f = 0; f < ENERGY_UPDATE_FIELD_COUNT; f++) {
        if (energy_index_[f] < 0) continue;
        const energy_update_value_t &v = energy_.fields[f];
        const comm_signal_state_t st = v.state == ENERGY_UPDATE_VALID ? COMM_STATE_VALID :
                                       v.state == ENERGY_UPDATE_MISSING ? COMM_STATE_MISSING : COMM_STATE_INVALID;
        core.report(energy_index_[f], st, st == COMM_STATE_VALID ? v.value : 0.0, now_ms);   /* staged: one batch */
    }
    if (consumers_bound_) {
        /* Slot k holds list entry k; slots past the list are missing, and an invalid list (or a
         * rejected message) makes every slot invalid. Staged into the same batch. */
        const bool listed = energy_.consumers_state == ENERGY_UPDATE_VALID;
        const gmr_quality_t list_quality = listed ? GMR_MISSING :
            energy_.consumers_state == ENERGY_UPDATE_INVALID ? GMR_INVALID : GMR_MISSING;
        for (int k = 0; k < COMM_GMR_CONSUMER_SLOTS; k++) {
            if (listed && k < energy_.consumer_count) {
                const energy_update_consumer_t &c = energy_.consumers[k];
                gmr_value_t name, power;
                memset(&name, 0, sizeof name);
                memset(&power, 0, sizeof power);
                snprintf(name.text, sizeof name.text, "%s", c.name);
                power.f64 = c.power.value;
                const gmr_quality_t q = c.power.state == ENERGY_UPDATE_VALID ? GMR_VALID :
                                        c.power.state == ENERGY_UPDATE_MISSING ? GMR_MISSING : GMR_INVALID;
                core.report_extra((size_t)(2 * k), GMR_VALID, &name);
                core.report_extra((size_t)(2 * k + 1), q, &power);
            } else {
                core.report_extra((size_t)(2 * k), list_quality, nullptr);
                core.report_extra((size_t)(2 * k + 1), list_quality, nullptr);
            }
        }
    }
    if (!accepted) {
        diag.mqtt_bad_payload++;
        diag.updates_rejected++;
        return false;
    }
    diag.updates_accepted++;
    return true;
}

}  // namespace detail
}  // namespace smarthome
