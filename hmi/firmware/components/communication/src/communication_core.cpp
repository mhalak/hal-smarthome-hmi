#include "communication_core.h"

#include <math.h>
#include <string.h>

#include "communication_gmr.h"
#include "gmr_cabinet.h"

namespace smarthome {
namespace detail {
namespace {

const double kPow10[] = {1, 10, 100, 1000, 10000, 100000, 1000000};
const uint8_t kMaxDecimals = 6;

int width(comm_signal_type_t t) { return (t == COMM_SIGNAL_S32 || t == COMM_SIGNAL_U32) ? 2 : 1; }

bool raw_in_type(comm_signal_type_t t, int64_t raw)
{
    switch (t) {
    case COMM_SIGNAL_S16: return raw >= -32768 && raw <= 32767;
    case COMM_SIGNAL_U16: return raw >= 0 && raw <= 65535;
    case COMM_SIGNAL_S32: return raw >= INT32_MIN && raw <= INT32_MAX;
    case COMM_SIGNAL_U32: return raw >= 0 && raw <= (int64_t)UINT32_MAX;
    case COMM_SIGNAL_BOOL: return raw == 0 || raw == 1;
    }
    return false;
}

bool known_type(comm_signal_type_t t) { return t >= COMM_SIGNAL_S16 && t <= COMM_SIGNAL_BOOL; }

comm_error_t validate_signals(const comm_mapping_t &m)
{
    if (m.signal_count < 1 || m.signal_count > COMM_MAX_SIGNALS || !m.signals) return COMM_ERR_SIGNAL_COUNT;
    uint32_t bits = 0;
    for (int i = 0; i < m.signal_count; i++) {
        const comm_signal_def_t &s = m.signals[i];
        if (!s.id || !s.id[0] || !s.group || !s.group[0] || !known_type(s.type)) return COMM_ERR_SIGNAL_ID;
        for (int j = 0; j < i; j++)
            if (!strcmp(m.signals[j].id, s.id)) return COMM_ERR_DUPLICATE_ID;
        if (s.decimals > kMaxDecimals || (s.type == COMM_SIGNAL_BOOL && s.decimals != 0)) return COMM_ERR_DECIMALS;
        if (!isfinite(s.min) || !isfinite(s.max) || s.min > s.max) return COMM_ERR_RANGE;
        if (s.validity_bit >= 16 || (bits & (1u << s.validity_bit))) return COMM_ERR_VALIDITY_BIT;
        bits |= 1u << s.validity_bit;
    }
    return COMM_OK;
}

comm_error_t validate_mqtt(const comm_mapping_t &m, bool live)
{
    const bool heartbeat = m.mqtt_heartbeat_topic != nullptr;
    bool any_signal_topic = false;
    for (int i = 0; i < m.signal_count; i++) any_signal_topic = any_signal_topic || m.signals[i].mqtt_topic;
    /* Live telemetry has the energy update topic only (#104), and it may be unassigned (no data). */
    if (live && (heartbeat || any_signal_topic)) return COMM_ERR_SETTING;
    if (m.mqtt_energy_topic) {
        if (!m.mqtt_energy_topic[0]) return COMM_ERR_UNASSIGNED_MQTT;
        return heartbeat || any_signal_topic ? COMM_ERR_DUPLICATE_ID : COMM_OK;   /* one way in per value */
    }
    if (live) return COMM_OK;
    if (!heartbeat || !m.mqtt_heartbeat_topic[0]) return COMM_ERR_UNASSIGNED_MQTT;
    for (int i = 0; i < m.signal_count; i++) {
        const char *t = m.signals[i].mqtt_topic;
        if (!t || !t[0]) return COMM_ERR_UNASSIGNED_MQTT;
        if (heartbeat && !strcmp(t, m.mqtt_heartbeat_topic)) return COMM_ERR_DUPLICATE_ID;
        for (int j = 0; j < i; j++)
            if (m.signals[j].mqtt_topic && !strcmp(m.signals[j].mqtt_topic, t)) return COMM_ERR_DUPLICATE_ID;
    }
    return COMM_OK;
}

comm_error_t validate_rtu(const comm_mapping_t &m)
{
    if (m.rtu_slave_address < 1 || m.rtu_slave_address > 247 || m.rtu_bank_base < 0)
        return COMM_ERR_UNASSIGNED_RTU;
    if (m.rtu_commit_offset == kEnergyV2Commit) {
        /* Fixed signals only. Never apply the legacy 64-bit write mask to this layout. */
        const auto &base = *comm_production_mapping();
        if (m.rtu_bank_base != kEnergyV2Base || m.signal_count != 15 || m.signal_count != base.signal_count)
            return COMM_ERR_LAYOUT;
        for (int i = 0; i < m.signal_count; ++i) {
            const auto &a = m.signals[i], &b = base.signals[i];
            if (strcmp(a.id,b.id) || strcmp(a.group,b.group) || a.type != b.type || a.decimals != b.decimals ||
                a.reg_offset != b.reg_offset || a.word_order != b.word_order || a.validity_bit != b.validity_bit ||
                a.min != b.min || a.max != b.max || a.max_age_ms != b.max_age_ms)
                return COMM_ERR_LAYOUT;
        }
        return COMM_OK;
    }
    if (m.rtu_commit_offset <= COMM_BANK_HEADER_REGS || m.rtu_commit_offset >= COMM_MAX_BANK_REGS ||
        m.rtu_bank_base + m.rtu_commit_offset > 0xFFFF)
        return COMM_ERR_LAYOUT;
    uint64_t used = 0;
    for (int i = 0; i < m.signal_count; i++) {
        const comm_signal_def_t &s = m.signals[i];
        const int first = s.reg_offset, last = first + width(s.type) - 1;
        if (first < COMM_BANK_HEADER_REGS || last >= m.rtu_commit_offset) return COMM_ERR_LAYOUT;
        for (int r = first; r <= last; r++) {
            if (used & (1ull << r)) return COMM_ERR_LAYOUT;
            used |= 1ull << r;
        }
    }
    return COMM_OK;
}

}  // namespace

/* The transport arrives from a C caller and may hold any integer. Reading it as the enum type when it holds no
 * enumerator is undefined behaviour in C++, so it is compared as its integer representation. */
static bool transport_valid(const comm_config_t &c, bool *is_mqtt)
{
    static_assert(sizeof(comm_transport_t) == sizeof(unsigned), "comm_transport_t must be an int-sized enum");
    unsigned raw;
    memcpy(&raw, &c.transport, sizeof raw);
    *is_mqtt = raw == static_cast<unsigned>(COMM_TRANSPORT_MQTT);
    return raw == static_cast<unsigned>(COMM_TRANSPORT_MODBUS_RTU) || *is_mqtt;
}

comm_error_t validate_config(const comm_config_t &c, bool live_mqtt)
{
    if (!c.mapping) return COMM_ERR_NO_MAPPING;
    bool mqtt = false;
    if (!transport_valid(c, &mqtt)) return COMM_ERR_TRANSPORT;
    if (c.heartbeat_timeout_ms < 1000 || c.heartbeat_timeout_ms > 600000) return COMM_ERR_HEARTBEAT_TIMEOUT;
    if (c.mapping->version != COMM_MAPPING_VERSION) return COMM_ERR_MAPPING_VERSION;
    comm_error_t e = validate_signals(*c.mapping);
    if (e != COMM_OK) return e;
    if (live_mqtt && !mqtt) return COMM_ERR_SETTING;
    return mqtt ? validate_mqtt(*c.mapping, live_mqtt) : validate_rtu(*c.mapping);
}

comm_signal_state_t decode_raw(const comm_signal_def_t &def, int64_t raw, double *value)
{
    *value = NAN;
    if (!raw_in_type(def.type, raw)) return COMM_STATE_INVALID;
    /* Division by an exact power of ten is correctly rounded, so this equals the
     * decimal text the same number would parse to on the other transport. */
    const double v = (double)raw / kPow10[def.decimals];
    if (!(v >= def.min && v <= def.max)) return COMM_STATE_INVALID;
    *value = v;
    return COMM_STATE_VALID;
}

namespace {

gmr_type_t gmr_type_of(const comm_signal_def_t &d) { return d.type == COMM_SIGNAL_BOOL ? GMR_BOOL : GMR_F64; }

gmr_quality_t quality_of(comm_signal_state_t s)
{
    switch (s) {
    case COMM_STATE_VALID: return GMR_VALID;
    case COMM_STATE_STALE: return GMR_STALE;
    case COMM_STATE_INVALID: return GMR_INVALID;
    case COMM_STATE_MISSING: break;
    }
    return GMR_MISSING;
}

comm_signal_state_t state_of(gmr_quality_t q)
{
    switch (q) {
    case GMR_VALID: return COMM_STATE_VALID;
    case GMR_STALE: return COMM_STATE_STALE;
    case GMR_INVALID: return COMM_STATE_INVALID;
    case GMR_MISSING: break;
    }
    return COMM_STATE_MISSING;
}

gmr_sample_t make_sample(const comm_signal_def_t &d, comm_signal_state_t state, double value, uint64_t now_ms)
{
    gmr_sample_t s;
    memset(&s, 0, sizeof s);
    s.type = gmr_type_of(d);
    s.quality = quality_of(state);
    s.received_ms = now_ms;                 /* receive time only: no UTC is ever invented */
    if (state == COMM_STATE_VALID) {
        if (s.type == GMR_BOOL) s.value.boolean = value != 0.0 ? 1 : 0;
        else s.value.f64 = value;
    }
    return s;
}

/* The entity must be readable and writable by the transport, of the matching type, with a
 * TTL equal to the mapping's and a plausibility range that contains the mapping's. */
bool compatible_descriptor(const comm_signal_def_t &d, const gmr_descriptor_t &g)
{
    if (g.type != gmr_type_of(d)) return false;
    if (!(g.read_mask & GMR_TRANSPORT) || !(g.write_mask & GMR_TRANSPORT)) return false;
    if (g.max_age_ms != d.max_age_ms) return false;
    if (d.type != COMM_SIGNAL_BOOL && g.range_enabled && (g.min > d.min || g.max < d.max)) return false;
    return true;
}

}  // namespace

comm_error_t Core::reset(const comm_mapping_t *mapping, uint32_t heartbeat_timeout_ms, gmr_t *registry,
                         uint64_t now_ms)
{
    release();
    if (!mapping) return COMM_OK;
    if (!registry) return COMM_ERR_GMR;
    gmr_handle_t handles[COMM_MAX_SIGNALS] = {};
    for (int i = 0; i < mapping->signal_count; i++) {
        char name[GMR_NAME_CAP];
        gmr_descriptor_t g;
        if (!comm_gmr_name(&mapping->signals[i], name, sizeof name) ||
            gmr_find(registry, GMR_TRANSPORT, name, &handles[i]) != GMR_OK ||
            gmr_describe(registry, GMR_TRANSPORT, handles[i], &g) != GMR_OK ||
            !compatible_descriptor(mapping->signals[i], g))
            return COMM_ERR_GMR;
    }
    mapping_ = mapping;
    registry_ = registry;
    count_ = mapping->signal_count;
    timeout_ms_ = heartbeat_timeout_ms;
    memcpy(handles_, handles, sizeof handles_);
    gmr_update_t clear[COMM_MAX_SIGNALS];
    for (int i = 0; i < count_; i++) {
        clear[i].handle = handles_[i];
        clear[i].sample = make_sample(mapping->signals[i], COMM_STATE_MISSING, 0.0, now_ms);
    }
    if (!write(clear, (size_t)count_)) {       /* e.g. a clock that runs behind the registry's */
        release();
        return COMM_ERR_GMR;
    }
    return COMM_OK;
}

bool Core::owns(gmr_handle_t handle) const
{
    for (int i = 0; i < count_; i++)
        if (handles_[i] == handle) return true;
    for (size_t i = 0; i < extra_count_; i++)
        if (extras_[i].handle == handle) return true;
    return false;
}

static gmr_sample_t extra_sample(const Extra &e, gmr_quality_t quality, const gmr_value_t *value, uint64_t now_ms)
{
    gmr_sample_t s;
    memset(&s, 0, sizeof s);
    s.type = e.type;
    s.quality = quality;
    s.received_ms = now_ms;
    if (quality == GMR_VALID && value) s.value = *value;
    return s;
}

bool Core::bind_extras(const gmr_handle_t *handles, const gmr_type_t *types, size_t count, uint64_t now_ms)
{
    extra_count_ = 0;
    if (!registry_ || !handles || !types || count == 0 || count > kMaxExtras) return false;
    gmr_update_t *clear = batch_;
    for (size_t i = 0; i < count; i++) {
        gmr_descriptor_t d;
        if (gmr_describe(registry_, GMR_TRANSPORT, handles[i], &d) != GMR_OK || d.type != types[i] ||
            !(d.write_mask & GMR_TRANSPORT) || owns(handles[i]))
            return false;
        clear[i].handle = handles[i];
        memset(&clear[i].sample, 0, sizeof clear[i].sample);
        clear[i].sample.type = types[i];
        clear[i].sample.quality = GMR_MISSING;
        clear[i].sample.received_ms = now_ms;
    }
    if (!write(clear, count)) return false;
    memset(extras_, 0, sizeof extras_);
    for (size_t i = 0; i < count; i++) {
        extras_[i].handle = handles[i];
        extras_[i].type = types[i];
    }
    extra_count_ = count;
    return true;
}

void Core::report_extra(size_t i, gmr_quality_t quality, const gmr_value_t *value)
{
    if (i >= extra_count_) return;
    Extra &e = extras_[i];
    e.staged = true;
    e.staged_quality = quality;
    memset(&e.staged_value, 0, sizeof e.staged_value);
    if (quality == GMR_VALID && value) e.staged_value = *value;
}

void Core::note_mapped_written(gmr_handle_t handle)
{
    if (handle >= 1 && handle <= GMR_MAX_CAPACITY) mapped_written_[(handle - 1) / 64] |= 1ull << ((handle - 1) % 64);
}

void Core::note_failure(int32_t gmr_result)
{
    write_failures_++;
    last_result_ = gmr_result;
}

void Core::release()
{
    mapping_ = nullptr;
    registry_ = nullptr;
    count_ = 0;
    timeout_ms_ = 0;
    heartbeat_seen_ = alive_ = false;
    last_heartbeat_ms_ = 0;
    loss_epoch_ = write_failures_ = 0;
    loss_pending_ = false;
    last_result_ = 0;
    memset(handles_, 0, sizeof handles_);
    memset(slots_, 0, sizeof slots_);
    memset(mapped_written_, 0, sizeof mapped_written_);
    memset(extras_, 0, sizeof extras_);
    extra_count_ = 0;
}

bool Core::write(const gmr_update_t *updates, size_t count)
{
    if (count == 0) return true;
    const gmr_result_t r = gmr_write_batch(registry_, GMR_TRANSPORT, updates, count);
    if (r == GMR_OK) return true;
    write_failures_++;                      /* the registry refused the whole batch: nothing changed */
    last_result_ = (int32_t)r;
    return false;
}

void Core::report(int index, comm_signal_state_t reported, double value, uint64_t now_ms)
{
    (void)now_ms;
    Slot &s = slots_[index];
    s.staged = true;
    s.staged_state = reported;
    s.staged_value = reported == COMM_STATE_VALID ? value : 0.0;
}

bool Core::flush(uint64_t now_ms, bool commit_heartbeat)
{
    if (!registry_) return true;
    /* A v2 heartbeat proves liveness only if the entire snapshot is accepted. */
    const bool live = alive_ || commit_heartbeat;
    enum Plan : uint8_t { kLive, kHold, kPromote };
    gmr_update_t *updates = batch_;
    int index[COMM_MAX_SIGNALS];
    Plan plan[COMM_MAX_SIGNALS];
    size_t n = 0;
    for (int i = 0; i < count_; i++) {
        const Slot &s = slots_[i];
        gmr_sample_t sample;
        if (s.staged) {
            if (live) {
                plan[n] = kLive;
                sample = make_sample(mapping_->signals[i], s.staged_state, s.staged_value, now_ms);
            } else {
                /* Not proven alive yet: the registry shows the entity stale, the report waits
                 * for the heartbeat. Nothing here is ever visible as valid before that. */
                plan[n] = kHold;
                sample = make_sample(mapping_->signals[i], COMM_STATE_STALE, 0.0, now_ms);
            }
        } else if (live && s.held) {
            plan[n] = kPromote;             /* the heartbeat arrived: apply what was waiting for it */
            sample = make_sample(mapping_->signals[i], s.held_state, s.held_value, s.held_ms);
        } else {
            continue;
        }
        index[n] = i;
        updates[n].handle = handles_[i];
        updates[n].sample = sample;
        n++;
    }
    const size_t mapped = n;
    /* Extras are never held: before the source is proven alive they are written stale. */
    for (size_t i = 0; i < extra_count_; i++) {
        const Extra &e = extras_[i];
        if (!e.staged) continue;
        updates[n].handle = e.handle;
        updates[n].sample = live ? extra_sample(e, e.staged_quality, &e.staged_value, now_ms)
                                   : extra_sample(e, GMR_STALE, nullptr, now_ms);
        n++;
    }
    const bool ok = write(updates, n);
    if (ok && commit_heartbeat) heartbeat(now_ms);
    for (size_t i = 0; i < extra_count_; i++) {
        if (ok && extras_[i].staged) extras_[i].has = true;
        extras_[i].staged = false;
    }
    n = mapped;
    /* Slot state changes only once the registry accepted the batch. A refused batch keeps what
     * was held and drops what was staged: the source must send it again, so a rejected
     * transaction can never surface later under a newer receive time. */
    for (size_t k = 0; k < n && ok; k++) {
        Slot &s = slots_[index[k]];
        s.has = true;
        if (plan[k] == kHold) {
            s.held = true;
            s.held_state = s.staged_state;
            s.held_value = s.staged_value;
            s.held_ms = now_ms;
        } else {
            s.held = false;
        }
    }
    for (int i = 0; i < count_; i++) slots_[i].staged = false;
    return ok;
}

void Core::heartbeat(uint64_t now_ms)
{
    heartbeat_seen_ = alive_ = true;
    last_heartbeat_ms_ = now_ms;
}

/* One batch of stale markers; if the registry refuses it, each entity alone, and where it already
 * holds a later receive time, marked stale at that time. True only if every entity was invalidated. */
bool Core::write_stale(gmr_update_t *updates, size_t n, uint64_t now_ms)
{
    if (write(updates, n)) return true;
    bool all = true;
    for (size_t k = 0; k < n; k++) {
        gmr_result_t r = gmr_write(registry_, GMR_TRANSPORT, updates[k].handle, &updates[k].sample);
        if (r == GMR_OUT_OF_ORDER) {
            gmr_sample_t current;
            if (gmr_read(registry_, GMR_TRANSPORT, updates[k].handle, now_ms, &current) == GMR_OK) {
                updates[k].sample.received_ms = current.received_ms;
                r = gmr_write(registry_, GMR_TRANSPORT, updates[k].handle, &updates[k].sample);
            }
        }
        if (r != GMR_OK) all = false;
    }
    return all;
}

bool Core::invalidate(uint64_t now_ms)
{
    /* Everything this adapter wrote becomes stale in one atomic batch; values stay stale until
     * they are sent again. Entities it never wrote (and any other owner's) are left alone. */
    gmr_update_t *updates = batch_;
    size_t n = 0;
    for (int i = 0; i < count_; i++) {
        if (!slots_[i].has) continue;
        updates[n].handle = handles_[i];
        updates[n].sample = make_sample(mapping_->signals[i], COMM_STATE_STALE, 0.0, now_ms);
        n++;
    }
    for (size_t i = 0; i < extra_count_; i++) {
        if (!extras_[i].has) continue;
        updates[n].handle = extras_[i].handle;
        updates[n].sample = extra_sample(extras_[i], GMR_STALE, nullptr, now_ms);
        n++;
    }
    bool all = n == 0 || write_stale(updates, n, now_ms);
    /* Entities written through registry-mapped Modbus writes, in small batches (each atomic). */
    gmr_update_t chunk[8];
    size_t c = 0;
    for (gmr_handle_t h = 1; h <= GMR_MAX_CAPACITY; h++) {
        if (!(mapped_written_[(h - 1) / 64] & (1ull << ((h - 1) % 64)))) continue;
        gmr_descriptor_t d;
        if (gmr_describe(registry_, GMR_TRANSPORT, h, &d) != GMR_OK) { all = false; continue; }
        memset(&chunk[c], 0, sizeof chunk[c]);
        chunk[c].handle = h;
        chunk[c].sample.type = d.type;
        chunk[c].sample.quality = GMR_STALE;
        chunk[c].sample.received_ms = now_ms;
        if (++c == sizeof chunk / sizeof *chunk) { all = write_stale(chunk, c, now_ms) && all; c = 0; }
    }
    if (c) all = write_stale(chunk, c, now_ms) && all;
    return all;
}

void Core::lose_source(uint64_t now_ms)
{
    if(alive_)gmr_cabinet_disconnect(registry_,now_ms);
    alive_ = false;
    loss_epoch_++;
    if (!registry_) return;
    for (int i = 0; i < count_; i++) slots_[i].staged = slots_[i].held = false;   /* nothing sent before the loss may come back */
    for (size_t i = 0; i < extra_count_; i++) extras_[i].staged = false;
    /* A refused invalidation is retried by every expire() and masked in every snapshot. */
    loss_pending_ = !invalidate(now_ms);
}

bool Core::shutdown(uint64_t now_ms)
{
    if(alive_)gmr_cabinet_disconnect(registry_,now_ms);
    bool ok = true;
    if (registry_) ok = invalidate(now_ms);
    release();
    return ok;
}

uint32_t Core::heartbeat_age(uint64_t now_ms) const
{
    if (!heartbeat_seen_) return UINT32_MAX;
    const uint64_t age = now_ms > last_heartbeat_ms_ ? now_ms - last_heartbeat_ms_ : 0;   /* a clock behind the heartbeat is no age */
    return age >= UINT32_MAX ? UINT32_MAX - 1 : (uint32_t)age;   /* UINT32_MAX stays "never" */
}

void Core::expire(uint64_t now_ms)
{
    /* A clock that reads earlier than the last heartbeat never means a timeout (no unsigned underflow). */
    if (alive_ && now_ms > last_heartbeat_ms_ && now_ms - last_heartbeat_ms_ > timeout_ms_) lose_source(now_ms);
    if (registry_ && loss_pending_) loss_pending_ = !invalidate(now_ms);
    if (registry_) gmr_expire(registry_, now_ms);    /* per-signal TTL becomes visible to observers */
}

void Core::snapshot(uint64_t now_ms, comm_live_data_t *out)
{
    memset(out, 0, sizeof *out);
    if (!mapping_) return;
    expire(now_ms);
    out->mapping_version = mapping_->version;
    out->source = !heartbeat_seen_ ? COMM_SOURCE_NO_DATA : alive_ ? COMM_SOURCE_ALIVE : COMM_SOURCE_LOST;
    out->count = count_;
    gmr_sample_t samples[COMM_MAX_SIGNALS];
    gmr_versions_t versions;
    memset(&versions, 0, sizeof versions);
    const bool ok = gmr_read_batch(registry_, GMR_TRANSPORT, handles_, (size_t)count_, now_ms, samples, &versions) == GMR_OK;
    out->generation = (uint32_t)versions.generation;
    for (int i = 0; i < count_; i++) {
        const comm_signal_def_t &d = mapping_->signals[i];
        comm_signal_t &o = out->signals[i];
        o.id = d.id; o.group = d.group; o.type = d.type; o.value = NAN;
        if (!ok) { o.state = COMM_STATE_MISSING; continue; }   /* an unreadable registry is never a value */
        o.state = state_of(samples[i].quality);
        if (loss_pending_ && slots_[i].has && o.state == COMM_STATE_VALID) {   /* a refused invalidation is never shown as fresh */
            o.state = COMM_STATE_STALE;
            o.updated_ms = samples[i].received_ms;
            continue;
        }
        o.updated_ms = o.state == COMM_STATE_MISSING ? 0 : samples[i].received_ms;
        if (o.state == COMM_STATE_VALID)
            o.value = samples[i].type == GMR_BOOL ? (double)samples[i].value.boolean : samples[i].value.f64;
    }
}

}  // namespace detail

}  // namespace smarthome

extern "C" {

comm_error_t comm_parse_transport(const char *name, comm_transport_t *out)
{
    if (name && !strcmp(name, "modbus_rtu")) { *out = COMM_TRANSPORT_MODBUS_RTU; return COMM_OK; }
    if (name && !strcmp(name, "mqtt")) { *out = COMM_TRANSPORT_MQTT; return COMM_OK; }
    return COMM_ERR_TRANSPORT_NAME;
}

comm_error_t comm_validate_config(const comm_config_t *config)
{
    return config ? smarthome::detail::validate_config(*config) : COMM_ERR_NO_MAPPING;
}

const char *comm_error_name(comm_error_t e)
{
    static const char *const names[] = {
        "ok", "no_mapping", "mapping_version", "unassigned_mqtt", "unassigned_rtu", "signal_count",
        "signal_id", "duplicate_id", "decimals", "range", "layout", "validity_bit",
        "heartbeat_timeout", "transport_name", "transport", "setting", "disabled", "driver", "network", "gmr"};
    return (unsigned)e < sizeof names / sizeof *names ? names[e] : "unknown";
}

const comm_mapping_t *comm_production_mapping(void)
{
    /* Mirrors shared/config/communication_signal_mapping.v1.json (checked by the host
     * tests). Every transport assignment is deliberately unassigned. */
    static const comm_signal_def_t signals[] = {
        {"pv_power", "energy", COMM_SIGNAL_S32, 0, 0.0, 1000000.0, nullptr, 3, COMM_WORD_HIGH_FIRST, 0, 0},
        {"grid_power", "energy", COMM_SIGNAL_S32, 0, -1000000.0, 1000000.0, nullptr, 5, COMM_WORD_HIGH_FIRST, 1, 0},
        {"house_power", "energy", COMM_SIGNAL_S32, 0, 0.0, 1000000.0, nullptr, 7, COMM_WORD_HIGH_FIRST, 2, 0},
        /* Per-phase meter readings, appended: existing offsets, bits and handles are unchanged. */
        {"l1_current", "energy", COMM_SIGNAL_U16, 1, 0.0, 1000.0, nullptr, 9, COMM_WORD_HIGH_FIRST, 3, 0},
        {"l2_current", "energy", COMM_SIGNAL_U16, 1, 0.0, 1000.0, nullptr, 10, COMM_WORD_HIGH_FIRST, 4, 0},
        {"l3_current", "energy", COMM_SIGNAL_U16, 1, 0.0, 1000.0, nullptr, 11, COMM_WORD_HIGH_FIRST, 5, 0},
        {"l1_power", "energy", COMM_SIGNAL_S32, 0, -1000000.0, 1000000.0, nullptr, 12, COMM_WORD_HIGH_FIRST, 6, 0},
        {"l2_power", "energy", COMM_SIGNAL_S32, 0, -1000000.0, 1000000.0, nullptr, 14, COMM_WORD_HIGH_FIRST, 7, 0},
        {"l3_power", "energy", COMM_SIGNAL_S32, 0, -1000000.0, 1000000.0, nullptr, 16, COMM_WORD_HIGH_FIRST, 8, 0},
        /* Day counters (kWh), tariff import registers (kWh) and the battery, appended for the energy update
         * message (#104): existing offsets, bits and handles are unchanged. */
        {"pv_today_energy", "energy", COMM_SIGNAL_U32, 3, 0.0, 1000000.0, nullptr, 18, COMM_WORD_HIGH_FIRST, 9, 0},
        {"house_today_energy", "energy", COMM_SIGNAL_U32, 3, 0.0, 1000000.0, nullptr, 20, COMM_WORD_HIGH_FIRST, 10, 0},
        {"tariff_high_energy", "energy", COMM_SIGNAL_U32, 3, 0.0, 1000000.0, nullptr, 22, COMM_WORD_HIGH_FIRST, 11, 0},
        {"tariff_low_energy", "energy", COMM_SIGNAL_U32, 3, 0.0, 1000000.0, nullptr, 24, COMM_WORD_HIGH_FIRST, 12, 0},
        {"battery_power", "energy", COMM_SIGNAL_S32, 0, -1000000.0, 1000000.0, nullptr, 26, COMM_WORD_HIGH_FIRST, 13, 0},
        {"battery_soc", "energy", COMM_SIGNAL_U16, 1, 0.0, 100.0, nullptr, 28, COMM_WORD_HIGH_FIRST, 14, 0},
    };
    static const comm_mapping_t mapping = {COMM_MAPPING_VERSION, "production-unassigned", nullptr, -1, 0, 29, 15, signals,
                                           nullptr};
    return &mapping;
}

}  // extern "C"
