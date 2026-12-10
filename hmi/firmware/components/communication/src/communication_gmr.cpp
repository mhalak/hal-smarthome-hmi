#include "communication_gmr.h"

#include <stdio.h>
#include <string.h>

namespace {

bool ends_with(const char *s, const char *suffix)
{
    const size_t n = strlen(s), m = strlen(suffix);
    return n >= m && !strcmp(s + n - m, suffix);
}

}  // namespace

extern "C" {

bool comm_gmr_name(const comm_signal_def_t *signal, char *out, size_t capacity)
{
    if (!signal || !signal->id || !signal->group || !out || capacity == 0) return false;
    const int n = snprintf(out, capacity, "%s.%s", signal->group, signal->id);
    return n > 0 && (size_t)n < capacity;
}

static bool build_descriptor(const comm_signal_def_t &s, gmr_handle_t first_handle, int i, gmr_descriptor_t *d)
{
    memset(d, 0, sizeof *d);
    if (!comm_gmr_name(&s, d->name, sizeof d->name)) return false;
    snprintf(d->display_name, sizeof d->display_name, "%s", s.id);
    snprintf(d->group, sizeof d->group, "%s", s.group);
    snprintf(d->owner, sizeof d->owner, "communication");
    if (ends_with(s.id, "_power")) snprintf(d->unit, sizeof d->unit, "W");
    else if (ends_with(s.id, "_current")) snprintf(d->unit, sizeof d->unit, "A");
    else if (ends_with(s.id, "_energy")) snprintf(d->unit, sizeof d->unit, "kWh");
    else if (ends_with(s.id, "_soc")) snprintf(d->unit, sizeof d->unit, "%%");
    d->type = s.type == COMM_SIGNAL_BOOL ? GMR_BOOL : GMR_F64;
    d->read_mask = GMR_LOCAL | GMR_TRANSPORT | GMR_SIMULATOR | GMR_SYSTEM;
    d->write_mask = GMR_TRANSPORT;              /* telemetry producer only */
    d->max_age_ms = s.max_age_ms;
    d->range_enabled = s.type != COMM_SIGNAL_BOOL;
    d->min = s.min;
    d->max = s.max;
    d->handle = first_handle ? first_handle + (gmr_handle_t)i : 0;
    return true;
}

static bool consumer_descriptor(int k, bool power, gmr_descriptor_t *d)
{
    memset(d, 0, sizeof *d);
    snprintf(d->name, sizeof d->name, "energy.consumer_%d_%s", k, power ? "power" : "name");
    snprintf(d->display_name, sizeof d->display_name, "consumer_%d_%s", k, power ? "power" : "name");
    snprintf(d->group, sizeof d->group, "energy");
    snprintf(d->owner, sizeof d->owner, "communication");
    d->read_mask = GMR_LOCAL | GMR_TRANSPORT | GMR_SIMULATOR | GMR_SYSTEM;
    d->write_mask = GMR_TRANSPORT;              /* telemetry producer only */
    d->handle = (gmr_handle_t)(COMM_GMR_CONSUMER_FIRST_HANDLE + 2 * (k - 1) + (power ? 1 : 0));
    if (power) {
        snprintf(d->unit, sizeof d->unit, "W");
        d->type = GMR_F64;
        d->range_enabled = true;
        d->min = 0;
        d->max = 1000000;
    } else {
        d->type = GMR_TEXT;
    }
    return true;
}

/* A group registered together: the mapping signals, then (optionally) the consumer slots.
 * Descriptors are built one at a time, so no table of them is kept in RAM. */
struct Group {
    const comm_mapping_t *mapping;
    gmr_handle_t first_handle;
    bool consumers;
    size_t size() const { return (size_t)mapping->signal_count + (consumers ? 2 * COMM_GMR_CONSUMER_SLOTS : 0); }
    bool at(size_t i, gmr_descriptor_t *d) const
    {
        if (i < (size_t)mapping->signal_count) return build_descriptor(mapping->signals[i], first_handle, (int)i, d);
        i -= (size_t)mapping->signal_count;
        return consumer_descriptor((int)(i / 2) + 1, i % 2 != 0, d);
    }
};

/* Registration cannot be rolled back, so every entity is checked first: either the whole group
 * can be registered (or already is, identically), or nothing is registered. */
static gmr_result_t preflight(gmr_t *registry, const Group &group)
{
    gmr_versions_t v;
    if (gmr_versions(registry, &v) != GMR_OK) return GMR_BAD_ARGUMENT;
    size_t fresh = 0;                           /* entities that would be added */
    for (size_t i = 0; i < group.size(); i++) {
        gmr_descriptor_t w, have;
        if (!group.at(i, &w)) return GMR_BAD_ARGUMENT;
        if (w.handle > v.capacity) return GMR_CAPACITY;
        gmr_handle_t found = 0;
        const gmr_result_t f = gmr_find(registry, GMR_SYSTEM, w.name, &found);
        if (f == GMR_OK) {
            if (gmr_describe(registry, GMR_SYSTEM, found, &have) != GMR_OK) return GMR_CONFLICT;
            if (w.handle && found != w.handle) return GMR_CONFLICT;
            if (have.type != w.type || have.read_mask != w.read_mask || have.write_mask != w.write_mask ||
                have.max_age_ms != w.max_age_ms || have.range_enabled != w.range_enabled ||
                have.min != w.min || have.max != w.max || strcmp(have.unit, w.unit) ||
                have.modbus_mapped || have.mqtt_topic[0])
                return GMR_CONFLICT;
        } else if (f == GMR_DENIED) {
            return GMR_CONFLICT;                // the name exists but this actor may not read it: not ours
        } else if (f != GMR_NOT_FOUND) {
            return f;
        } else {
            fresh++;
        }
        if (f == GMR_NOT_FOUND && w.handle) {
            const gmr_result_t slot = gmr_describe(registry, GMR_SYSTEM, w.handle, &have);
            if (slot != GMR_NOT_FOUND) return GMR_CONFLICT;   /* the slot is taken by another entity */
        }
    }
    return v.count + fresh <= v.capacity ? GMR_OK : GMR_CAPACITY;
}

static gmr_result_t register_group(gmr_t *registry, const Group &group)
{
    const comm_mapping_t *m = group.mapping;
    if (!registry || !m || !m->signals || m->signal_count < 1 || m->signal_count > COMM_MAX_SIGNALS)
        return GMR_BAD_ARGUMENT;
    const gmr_result_t pre = preflight(registry, group);
    if (pre != GMR_OK) return pre;
    for (size_t i = 0; i < group.size(); i++) {
        gmr_descriptor_t d;
        if (!group.at(i, &d)) return GMR_BAD_ARGUMENT;
        gmr_handle_t h = 0;
        const gmr_result_t r = gmr_register(registry, &d, &h);
        if (r != GMR_OK) return r;
    }
    return GMR_OK;
}

gmr_result_t comm_gmr_register_mapping(gmr_t *registry, const comm_mapping_t *mapping, gmr_handle_t first_handle)
{
    return register_group(registry, Group{mapping, first_handle, false});
}

gmr_result_t comm_gmr_bootstrap_energy(gmr_t *registry)
{
    return register_group(registry, Group{comm_production_mapping(), COMM_GMR_ENERGY_FIRST_HANDLE, true});
}

}  // extern "C"
