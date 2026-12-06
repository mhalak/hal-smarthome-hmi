#include "diagnostic_core.h"

#include <string.h>

enum { RETAINED_MAGIC = 0x44434F52u, RETAINED_VERSION = 1u, LAST_GROUP = 0x0Au, DTC_BIT = 0x8000u };

bool hmi_dcore_id_valid(uint32_t id)
{
    const uint32_t group = id >> 16;
    return id <= 0xFFFFFFu && group >= 1 && group <= LAST_GROUP && (id & 0xFFFFu) != 0;
}

hmi_dcore_kind_t hmi_dcore_id_kind(uint32_t id)
{
    return (id & DTC_BIT) ? HMI_DCORE_DTC : HMI_DCORE_CHECKPOINT;
}

static uint32_t checksum(const hmi_dcore_retained_t *r)
{
    const uint32_t words[5] = {r->magic, r->version, r->boot_id, r->last_checkpoint, r->checkpoint_count};
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < 5; i++)
        for (int b = 0; b < 4; b++) h = (h ^ ((words[i] >> (8 * b)) & 0xFFu)) * 16777619u;
    return h;
}

static void retain(hmi_dcore_t *core, uint32_t last, uint32_t count)
{
    hmi_dcore_retained_t *r = core->config.retained;
    if (!r) return;
    r->magic = RETAINED_MAGIC;
    r->version = RETAINED_VERSION;
    r->boot_id = core->boot_id;
    r->last_checkpoint = last;
    r->checkpoint_count = count;
    r->checksum = checksum(r);
}

static void enter(hmi_dcore_t *core) { if (core->config.lock) core->config.lock(core->config.context); }
static void leave(hmi_dcore_t *core) { if (core->config.unlock) core->config.unlock(core->config.context); }

static hmi_dcore_stamp_t stamp(const hmi_dcore_t *core)
{
    hmi_dcore_stamp_t s = {false, 0, core->boot_id};
    uint64_t ms = 0;
    if (core->config.clock && core->config.clock(core->config.context, &ms)) { s.time_known = true; s.time_ms = ms; }
    return s;
}

static void notify(hmi_dcore_t *core, const hmi_dcore_event_t *event)
{
    if (core->config.notify && !core->config.notify(core->config.context, event)) {
        if (core->status.notify_failures != UINT32_MAX) core->status.notify_failures++;
    }
}

static void push_event(hmi_dcore_t *core, hmi_dcore_event_t event)
{
    if (core->seq != UINT32_MAX) core->seq++;
    event.seq = core->seq;
    size_t slot;
    if (core->event_count < HMI_DCORE_EVENTS) {
        slot = (core->event_head + core->event_count) % HMI_DCORE_EVENTS;
        core->event_count++;
    } else {
        slot = core->event_head;
        core->event_head = (core->event_head + 1) % HMI_DCORE_EVENTS;
        if (core->status.overwritten_events != UINT32_MAX) core->status.overwritten_events++;
    }
    core->events[slot] = event;
    notify(core, &event);
}

hmi_dcore_result_t hmi_dcore_init(hmi_dcore_t *core, const hmi_dcore_config_t *config)
{
    if (!core || !config || (bool)config->lock != (bool)config->unlock) return HMI_DCORE_BAD_ARGUMENT;
    if (config->reset < HMI_DCORE_RESET_POWER_ON || config->reset > HMI_DCORE_RESET_UNSUPPORTED) return HMI_DCORE_BAD_ARGUMENT;
    memset(core, 0, sizeof *core);
    core->config = *config;
    core->previous.reset = config->reset;
    const hmi_dcore_retained_t *r = config->retained;
    if (config->reset == HMI_DCORE_RESET_POWER_ON) {
        core->previous.state = HMI_DCORE_PREVIOUS_NONE;
    } else if (!r || config->reset == HMI_DCORE_RESET_UNSUPPORTED) {
        core->previous.state = HMI_DCORE_PREVIOUS_UNSUPPORTED;
    } else if (r->magic == RETAINED_MAGIC && r->version == RETAINED_VERSION && r->checksum == checksum(r)) {
        core->previous.state = HMI_DCORE_PREVIOUS_VALID;
        core->previous.boot_id = r->boot_id;
        core->previous.last_checkpoint = r->last_checkpoint;
        core->previous.checkpoint_count = r->checkpoint_count;
    } else {
        core->previous.state = HMI_DCORE_PREVIOUS_CORRUPT;
    }
    /* Boot identity continues from a trustworthy previous run; otherwise it restarts at 1 (a cold boot or an
     * unreadable record cannot be told apart from boot 1, which the previous state makes explicit). */
    core->boot_id = (core->previous.state == HMI_DCORE_PREVIOUS_VALID && core->previous.boot_id != UINT32_MAX)
                        ? core->previous.boot_id + 1 : 1;
    core->status.boot_id = core->boot_id;
    retain(core, 0, 0);
    core->ready = true;
    return HMI_DCORE_OK;
}

hmi_dcore_result_t hmi_dcore_checkpoint(hmi_dcore_t *core, uint32_t id)
{
    if (!core || !core->ready) return HMI_DCORE_BAD_ARGUMENT;
    if (!hmi_dcore_id_valid(id) || hmi_dcore_id_kind(id) != HMI_DCORE_CHECKPOINT) return HMI_DCORE_BAD_ID;
    enter(core);
    hmi_dcore_event_t e;
    memset(&e, 0, sizeof e);
    e.id = id;
    e.kind = HMI_DCORE_CHECKPOINT;
    e.at = stamp(core);
    const uint32_t count = core->config.retained ? core->config.retained->checkpoint_count : 0;
    retain(core, id, count == UINT32_MAX ? count : count + 1);
    push_event(core, e);
    leave(core);
    return HMI_DCORE_OK;
}

static hmi_dcore_dtc_t *find(hmi_dcore_t *core, uint32_t id)
{
    for (size_t i = 0; i < core->dtc_count; i++)
        if (core->dtcs[i].id == id) return &core->dtcs[i];
    return NULL;
}

hmi_dcore_result_t hmi_dcore_report_dtc(hmi_dcore_t *core, uint32_t id, const void *context, size_t length)
{
    if (!core || !core->ready || length > HMI_DCORE_CONTEXT_CAP || (length && !context)) return HMI_DCORE_BAD_ARGUMENT;
    if (!hmi_dcore_id_valid(id) || hmi_dcore_id_kind(id) != HMI_DCORE_DTC) return HMI_DCORE_BAD_ID;
    enter(core);
    hmi_dcore_dtc_t *d = find(core, id);
    hmi_dcore_result_t result = HMI_DCORE_OK;
    if (!d && core->dtc_count == HMI_DCORE_DTCS) {
        if (core->status.dropped_dtcs != UINT32_MAX) core->status.dropped_dtcs++;
        result = HMI_DCORE_CAPACITY;
    } else {
        const hmi_dcore_stamp_t now = stamp(core);
        if (!d) {
            d = &core->dtcs[core->dtc_count++];
            memset(d, 0, sizeof *d);
            d->id = id;
            d->first = now;
        }
        d->active = true;
        if (d->count != UINT32_MAX) d->count++;
        d->last = now;
        d->context_length = (uint8_t)length;
        memset(d->context, 0, sizeof d->context);
        if (length) memcpy(d->context, context, length);
        hmi_dcore_event_t e;
        memset(&e, 0, sizeof e);
        e.id = id;
        e.kind = HMI_DCORE_DTC;
        e.at = now;
        e.context_length = d->context_length;
        memcpy(e.context, d->context, sizeof e.context);
        push_event(core, e);
    }
    leave(core);
    return result;
}

hmi_dcore_result_t hmi_dcore_clear_dtc(hmi_dcore_t *core, uint32_t id)
{
    if (!core || !core->ready) return HMI_DCORE_BAD_ARGUMENT;
    if (!hmi_dcore_id_valid(id) || hmi_dcore_id_kind(id) != HMI_DCORE_DTC) return HMI_DCORE_BAD_ID;
    enter(core);
    hmi_dcore_dtc_t *d = find(core, id);
    hmi_dcore_result_t result = HMI_DCORE_NOT_FOUND;
    if (d && d->active) { d->active = false; result = HMI_DCORE_OK; }
    leave(core);
    return result;
}

static hmi_dcore_result_t copy_dtcs(hmi_dcore_t *core, bool only_active, hmi_dcore_dtc_t *out, size_t cap, size_t *written)
{
    if (!core || !core->ready || !written || (cap && !out)) return HMI_DCORE_BAD_ARGUMENT;
    enter(core);
    size_t need = 0;
    for (size_t i = 0; i < core->dtc_count; i++) need += (!only_active || core->dtcs[i].active) ? 1 : 0;
    hmi_dcore_result_t result = HMI_DCORE_OK;
    if (need > cap) result = HMI_DCORE_CAPACITY;
    else {
        size_t n = 0;
        for (size_t i = 0; i < core->dtc_count; i++)
            if (!only_active || core->dtcs[i].active) out[n++] = core->dtcs[i];
    }
    *written = need;
    leave(core);
    return result;
}

hmi_dcore_result_t hmi_dcore_query_active(hmi_dcore_t *core, hmi_dcore_dtc_t *out, size_t cap, size_t *written)
{
    return copy_dtcs(core, true, out, cap, written);
}

hmi_dcore_result_t hmi_dcore_query_history(hmi_dcore_t *core, hmi_dcore_dtc_t *out, size_t cap, size_t *written)
{
    return copy_dtcs(core, false, out, cap, written);
}

hmi_dcore_result_t hmi_dcore_query_events(hmi_dcore_t *core, hmi_dcore_event_t *out, size_t cap, size_t *written)
{
    if (!core || !core->ready || !written || (cap && !out)) return HMI_DCORE_BAD_ARGUMENT;
    enter(core);
    hmi_dcore_result_t result = HMI_DCORE_OK;
    if (core->event_count > cap) result = HMI_DCORE_CAPACITY;
    else
        for (size_t i = 0; i < core->event_count; i++) out[i] = core->events[(core->event_head + i) % HMI_DCORE_EVENTS];
    *written = core->event_count;
    leave(core);
    return result;
}

hmi_dcore_result_t hmi_dcore_previous(hmi_dcore_t *core, hmi_dcore_previous_t *out)
{
    if (!core || !core->ready || !out) return HMI_DCORE_BAD_ARGUMENT;
    enter(core);
    *out = core->previous;
    leave(core);
    return HMI_DCORE_OK;
}

hmi_dcore_result_t hmi_dcore_status(hmi_dcore_t *core, hmi_dcore_status_t *out)
{
    if (!core || !core->ready || !out) return HMI_DCORE_BAD_ARGUMENT;
    enter(core);
    *out = core->status;
    leave(core);
    return HMI_DCORE_OK;
}
