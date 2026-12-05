#include "communication_adapter.h"
#include "communication_adapter_c.h"

#include <stdio.h>
#include <string.h>

#include "communication_core.h"
#include "communication_manifest_wire.h"
#include "communication_mqtt.h"
#include "communication_rtu.h"

namespace smarthome {

/* Both backends are members, but only the selected one is ever initialized or fed. */
namespace {

/* Staged manifest delivery port (#71): injected authority, the private wire/staging machine and the ingress fence. */
struct ManifestPort {
    ManifestAuthority auth = {nullptr, nullptr, nullptr};
    bool installed = false;       /* an authority was injected before start() */
    bool enabled = false;         /* configured by the last successful start() */
    ManifestWire wire;
    uint32_t owner = 0;           /* principal of the last accepted begin: revoked when the connection goes */
    uint32_t fence = 0;           /* bumped at every connection change and stop: an older claim is never answered */
};

bool stage_authorize(void *c, StageOp op, uint32_t principal)
{
    ManifestPort *p = static_cast<ManifestPort *>(c);
    return p->auth.authorize && p->auth.authorize(p->auth.ctx, static_cast<ManifestOp>(op), principal);
}

/* "<prefix>/_mgmt/manifest/<begin|chunk|commit|abort>" exactly; anything else is not a management request. */
bool manifest_step(const char *prefix, const char *topic, const char **step)
{
    static const char kRoot[] = "/_mgmt/manifest/";
    const size_t pn = strlen(prefix), rn = sizeof kRoot - 1;
    if (!pn || strncmp(topic, prefix, pn) != 0 || strncmp(topic + pn, kRoot, rn) != 0) return false;
    const char *leaf = topic + pn + rn;
    if (strcmp(leaf, "begin") && strcmp(leaf, "chunk") && strcmp(leaf, "commit") && strcmp(leaf, "abort")) return false;
    *step = leaf;
    return true;
}

void put_manifest_reply(comm_mqtt_reply_t &r, const char *prefix, const char *text, size_t length)
{
    memset(&r, 0, sizeof r);
    snprintf(r.topic, sizeof r.topic, "%s/_mgmt/manifest/reply", prefix);
    if (length >= sizeof r.payload) length = sizeof r.payload - 1;
    memcpy(r.payload, text, length);
    r.length = (uint16_t)length;
}

bool manifest_request(ManifestPort &m, comm_diagnostics_t &diag, comm_mqtt_reply_t &reply, const char *prefix, uint64_t now_ms,
                      const char *step, const uint8_t *payload, size_t length, bool retained)
{
    if (retained) { diag.mqtt_retained_ignored++; return false; }   /* a replayed request is never input */
    m.wire.stage().tick(now_ms);
    const uint32_t principal = m.auth.principal ? m.auth.principal(m.auth.ctx, COMM_TRANSPORT_MQTT) : 0;
    WireReply out;
    if (principal == 0) {
        out.length = (size_t)snprintf(out.text, sizeof out.text, "v1;0;%s;err;unauthorized", step);
    } else {
        if (!m.wire.on_message(now_ms, principal, step, payload, length, &out)) return false;
        if (!strcmp(step, "begin") && out.length >= 3 && !strcmp(out.text + out.length - 3, ";ok")) m.owner = principal;
    }
    put_manifest_reply(reply, prefix, out.text, out.length);
    return true;
}

}  // namespace

struct CommunicationAdapter::Impl {
    bool running = false;
    comm_config_t config = {};
    detail::Core core;
    detail::RtuBackend rtu;
    detail::MqttBackend mqtt;
    comm_diagnostics_t diag = {};
    bool mqtt_connected = false;
    char named_prefix[detail::kNamedPrefixMax + 1] = {};
    int32_t rtu_dir_base = -1;
    comm_mqtt_reply_t reply = {};
    bool has_reply = false;
    ManifestPort manifest;
};

CommunicationAdapter::CommunicationAdapter() : impl_(new Impl) {}
CommunicationAdapter::~CommunicationAdapter() { delete impl_; }

comm_error_t CommunicationAdapter::start(const comm_config_t &config, uint64_t now_ms)
{
    stop(now_ms);                                   /* a restart first marks what the old run wrote as stale */
    const comm_error_t e = detail::validate_config(config);
    if (e != COMM_OK) return e;
    Impl &s = *impl_;
    s.config = config;
    if (config.transport == COMM_TRANSPORT_MODBUS_RTU && config.registry) {
        /* The legacy bank and registry-mapped entities must never share an address. */
        const int first = config.mapping->rtu_bank_base, last = first + config.mapping->rtu_commit_offset;
        for (int a = first; a <= last; a++) {
            gmr_handle_t h;
            uint16_t offset;
            if (gmr_find_by_modbus(config.registry, GMR_SYSTEM, GMR_ACCESS_READ, (uint16_t)a, &h, &offset, nullptr, nullptr) != GMR_NOT_FOUND)
                return COMM_ERR_LAYOUT;
        }
    }
    uint32_t dir_capacity = 0;
    if (config.transport == COMM_TRANSPORT_MODBUS_RTU && s.rtu_dir_base >= 0) {
        /* The directory window must be clear of the legacy bank, of every registry-mapped value, and of 0xFFFF. */
        gmr_versions_t v;
        if (!config.registry || gmr_versions(config.registry, &v) != GMR_OK) return COMM_ERR_GMR;
        dir_capacity = (uint32_t)v.capacity;
        comm_span_t spans[2];
        size_t span_count = 0;
        const comm_error_t se = comm_rtu_reserved_spans(config.mapping, s.rtu_dir_base, dir_capacity, spans, 2, &span_count);
        if (se != COMM_OK) return se;
        const uint32_t first = (uint32_t)s.rtu_dir_base, last = first + detail::DirectoryOps::words(dir_capacity) - 1;
        for (uint32_t a = first; a <= last; a++) {
            gmr_handle_t h;
            uint16_t offset;
            if (gmr_find_by_modbus(config.registry, GMR_SYSTEM, GMR_ACCESS_READ, (uint16_t)a, &h, &offset, nullptr, nullptr) != GMR_NOT_FOUND)
                return COMM_ERR_LAYOUT;
        }
    }
    if (config.transport == COMM_TRANSPORT_MQTT && s.named_prefix[0]) {
        /* Named-operation request and reply topics all live under the prefix. A legacy input there could be
         * swallowed by, or be fed by, a reply: the sets must be disjoint, so it is refused at start. */
        if (detail::NamedMqtt::topic_under(s.named_prefix, config.mapping->mqtt_heartbeat_topic)) return COMM_ERR_DUPLICATE_ID;
        for (int i = 0; i < config.mapping->signal_count; i++)
            if (detail::NamedMqtt::topic_under(s.named_prefix, config.mapping->signals[i].mqtt_topic)) return COMM_ERR_DUPLICATE_ID;
    }
    if (s.manifest.installed && (config.transport != COMM_TRANSPORT_MQTT || !s.named_prefix[0])) return COMM_ERR_SETTING;
    if (!s.manifest.wire.stage().configure(s.manifest.installed, StageHooks{stage_authorize, &s.manifest}, StageLimits{}))
        return COMM_ERR_SETTING;                    /* an owner activation is still open: do not reconfigure under it */
    s.manifest.enabled = s.manifest.installed;
    s.manifest.owner = 0;
    const comm_error_t bound = s.core.reset(config.mapping, config.heartbeat_timeout_ms, config.registry, now_ms);
    if (bound != COMM_OK) return bound;
    memset(&s.diag, 0, sizeof s.diag);
    s.diag.transport = config.transport;
    s.mqtt_connected = false;
    if (config.transport == COMM_TRANSPORT_MODBUS_RTU) {
        s.rtu.init(config.mapping, s.rtu_dir_base, dir_capacity);
        s.diag.rtu_initialized = true;
    } else {
        s.mqtt.init(config.mapping, s.named_prefix);
        s.diag.mqtt_initialized = true;
    }
    s.running = s.diag.running = true;
    return COMM_OK;
}

bool CommunicationAdapter::stop(uint64_t now_ms)
{
    Impl &s = *impl_;
    s.running = false;
    if (s.manifest.owner) s.manifest.wire.stage().revoke(s.manifest.owner);   /* an open apply is recorded, never acknowledged */
    s.manifest.fence++;
    s.has_reply = false;
    /* Without a tick nothing would ever age these values out (TTL 0 means none), so everything
     * this adapter wrote is marked stale now, whatever the registry's other owners hold. */
    const bool ok = s.core.shutdown(now_ms);
    memset(&s.diag, 0, sizeof s.diag);
    s.mqtt_connected = false;
    return ok;
}

bool CommunicationAdapter::running() const { return impl_->running; }

void CommunicationAdapter::tick(uint64_t now_ms)
{
    if (!impl_->running) return;
    impl_->core.expire(now_ms);
    if (impl_->manifest.enabled) impl_->manifest.wire.stage().tick(now_ms);
    if (impl_->config.transport == COMM_TRANSPORT_MODBUS_RTU) impl_->rtu.check_directory(impl_->core, impl_->diag);   /* a late collision is exposed promptly */
}

void CommunicationAdapter::snapshot(uint64_t now_ms, comm_live_data_t *out)
{
    if (!out) return;
    impl_->core.snapshot(now_ms, out);
}

comm_diagnostics_t CommunicationAdapter::diagnostics(uint64_t now_ms) const
{
    comm_diagnostics_t d = impl_->diag;
    d.heartbeat_age_ms = impl_->core.heartbeat_age(now_ms);
    d.gmr_write_failures = impl_->core.write_failures();
    d.gmr_last_result = impl_->core.last_result();
    d.connected = d.transport == COMM_TRANSPORT_MQTT ? impl_->mqtt_connected : d.rtu_frames_ok > 0;
    return d;
}

bool CommunicationAdapter::on_mqtt_message(uint64_t now_ms, const char *topic, const uint8_t *payload,
                                           size_t length, bool retained)
{
    Impl &s = *impl_;
    if (!s.running) return false;
    if (s.config.transport != COMM_TRANSPORT_MQTT) { s.diag.inactive_input_rejected++; return false; }
    s.core.expire(now_ms);
    if (!s.mqtt_connected) { s.diag.mqtt_dropped_disconnected++; return false; }  /* no session: a late callback is not input */
    s.has_reply = false;
    const char *step = nullptr;
    if (s.manifest.enabled && manifest_step(s.named_prefix, topic, &step)) {
        const bool handled = manifest_request(s.manifest, s.diag, s.reply, s.named_prefix, now_ms, step, payload, length, retained);
        s.has_reply = handled && s.reply.length > 0;
        return handled;
    }
    const bool ok = s.mqtt.on_message(s.core, s.diag, now_ms, topic, payload, length, retained, &s.reply);   /* flushed inside */
    s.has_reply = s.reply.length > 0;
    return ok;
}

comm_error_t CommunicationAdapter::set_rtu_directory_base(int32_t base)
{
    if (base < -1 || base > 0xFFFF) return COMM_ERR_SETTING;
    impl_->rtu_dir_base = base;
    return COMM_OK;
}

comm_error_t CommunicationAdapter::set_named_mqtt_prefix(const char *prefix)
{
    Impl &s = *impl_;
    if (prefix && prefix[0] && !detail::NamedMqtt::prefix_valid(prefix)) return COMM_ERR_SETTING;
    s.named_prefix[0] = 0;
    if (prefix && prefix[0]) strcpy(s.named_prefix, prefix);
    return COMM_OK;
}

comm_error_t CommunicationAdapter::set_manifest_authority(const ManifestAuthority *authority)
{
    Impl &s = *impl_;
    if (s.running) return COMM_ERR_SETTING;
    if (!authority) { s.manifest.auth = ManifestAuthority{nullptr, nullptr, nullptr}; s.manifest.installed = false; return COMM_OK; }
    if (!authority->principal || !authority->authorize) return COMM_ERR_SETTING;
    s.manifest.auth = *authority;
    s.manifest.installed = true;
    return COMM_OK;
}

bool CommunicationAdapter::set_manifest_active_revision(uint64_t revision)
{
    return impl_->manifest.wire.stage().set_active_revision(revision);
}

bool CommunicationAdapter::claim_manifest(uint64_t now_ms, ManifestJob *job)
{
    Impl &s = *impl_;
    if (!job || !s.running || !s.manifest.enabled) return false;
    StageJob sj;
    if (s.manifest.wire.claim_apply(now_ms, &sj) != StageResult::OK) return false;
    job->data = sj.data;
    job->length = sj.length;
    job->revision = sj.revision;
    job->session = sj.session;
    job->principal = sj.principal;
    job->token = sj.token;
    job->fence = s.manifest.fence;
    return true;
}

bool CommunicationAdapter::finish_manifest(uint64_t now_ms, const ManifestJob &job, int status)
{
    (void)now_ms;
    Impl &s = *impl_;
    if (!s.manifest.enabled) return false;
    StageJob sj;
    sj.data = job.data; sj.length = job.length; sj.revision = job.revision;
    sj.session = job.session; sj.principal = job.principal; sj.token = job.token;
    WireReply out;
    const StageResult r = s.manifest.wire.finish_apply(sj, status, &out);
    if (r != StageResult::OK && r != StageResult::APPLY_FAILED && r != StageResult::UNAUTHORIZED) return false;
    /* UNAUTHORIZED here means the principal was revoked mid-apply: recorded, never acknowledged. */
    if (r != StageResult::UNAUTHORIZED && s.running && s.mqtt_connected && job.fence == s.manifest.fence) {
        put_manifest_reply(s.reply, s.named_prefix, out.text, out.length);
        s.has_reply = true;
    }
    return true;
}

bool CommunicationAdapter::take_mqtt_reply(comm_mqtt_reply_t *out)
{
    Impl &s = *impl_;
    if (!s.has_reply || !out) return false;
    *out = s.reply;
    s.has_reply = false;
    return true;
}

void CommunicationAdapter::on_mqtt_connection(uint64_t now_ms, bool connected)
{
    Impl &s = *impl_;
    if (!s.running) return;
    if (s.config.transport != COMM_TRANSPORT_MQTT) { s.diag.inactive_input_rejected++; return; }
    s.core.expire(now_ms);
    s.mqtt_connected = connected;
    s.manifest.fence++;                                /* a claim made on the old broker session is never answered */
    if (s.manifest.owner) s.manifest.wire.stage().revoke(s.manifest.owner);
    s.has_reply = false;                              /* a reply of an earlier session is never sent into a new one */
    if (!connected) s.core.lose_source(now_ms);   /* nothing received before the drop may stay fresh */
}

size_t CommunicationAdapter::on_rtu_frame(uint64_t now_ms, const uint8_t *frame, size_t length,
                                          uint8_t *response, size_t response_capacity)
{
    Impl &s = *impl_;
    if (!s.running) return 0;
    if (s.config.transport != COMM_TRANSPORT_MODBUS_RTU) { s.diag.inactive_input_rejected++; return 0; }
    s.core.expire(now_ms);
    return s.rtu.on_frame(s.core, s.diag, now_ms, frame, length, response, response_capacity);   /* flushed inside */
}

}  // namespace smarthome

/* C bridge: one process-wide instance, created on first use. */
namespace {
smarthome::CommunicationAdapter &instance()
{
    static smarthome::CommunicationAdapter adapter;
    return adapter;
}
}  // namespace

extern "C" {
comm_error_t comm_adapter_start(const comm_config_t *config, uint64_t now_ms)
{
    if (!config) { instance().stop(now_ms); return COMM_ERR_NO_MAPPING; }
    return instance().start(*config, now_ms);
}
bool comm_adapter_stop(uint64_t now_ms) { return instance().stop(now_ms); }
void comm_adapter_tick(uint64_t now_ms) { instance().tick(now_ms); }
bool comm_adapter_running(void) { return instance().running(); }
void comm_adapter_snapshot(uint64_t now_ms, comm_live_data_t *out) { instance().snapshot(now_ms, out); }
void comm_adapter_diagnostics(uint64_t now_ms, comm_diagnostics_t *out)
{
    if (out) *out = instance().diagnostics(now_ms);
}
bool comm_adapter_on_mqtt_message(uint64_t now_ms, const char *topic, const uint8_t *payload, size_t length,
                                  bool retained)
{
    return instance().on_mqtt_message(now_ms, topic, payload, length, retained);
}
void comm_adapter_on_mqtt_connection(uint64_t now_ms, bool connected) { instance().on_mqtt_connection(now_ms, connected); }
comm_error_t comm_adapter_set_named_mqtt_prefix(const char *prefix) { return instance().set_named_mqtt_prefix(prefix); }
comm_error_t comm_adapter_set_rtu_directory_base(int32_t base) { return instance().set_rtu_directory_base(base); }
comm_error_t comm_rtu_reserved_spans(const comm_mapping_t *mapping, int32_t directory_base, uint32_t registry_capacity,
                                     comm_span_t *out, size_t out_capacity, size_t *count)
{
    if (!count) return COMM_ERR_SETTING;
    *count = 0;
    if (!mapping) return COMM_ERR_NO_MAPPING;
    if ((!out && out_capacity) || directory_base < -1 || directory_base > 0xFFFF) return COMM_ERR_SETTING;
    if (directory_base >= 0 && registry_capacity == 0) return COMM_ERR_SETTING;

    comm_span_t found[2];
    size_t n = 0;
    if (mapping->rtu_bank_base >= 0) {
        if (mapping->rtu_commit_offset <= COMM_BANK_HEADER_REGS) return COMM_ERR_LAYOUT;
        const uint64_t first = (uint64_t)mapping->rtu_bank_base, words = (uint64_t)mapping->rtu_commit_offset + 1;
        if (first + words - 1 > 0xFFFFu) return COMM_ERR_LAYOUT;
        found[n++] = comm_span_t{COMM_SPAN_RTU_LEGACY_BANK, (uint32_t)first, (uint32_t)words};
    }
    if (directory_base >= 0) {
        const uint64_t first = (uint64_t)directory_base, words = 16ull + 105ull * registry_capacity;
        if (first + words - 1 > 0xFFFFu) return COMM_ERR_LAYOUT;
        found[n++] = comm_span_t{COMM_SPAN_RTU_DIRECTORY, (uint32_t)first, (uint32_t)words};
    }
    if (n == 2) {
        if (found[1].first < found[0].first) { const comm_span_t t = found[0]; found[0] = found[1]; found[1] = t; }
        if ((uint64_t)found[0].first + found[0].words > found[1].first) return COMM_ERR_LAYOUT;   /* one register of overlap is a conflict */
    }
    if (out_capacity < n) { *count = n; return COMM_ERR_RANGE; }
    for (size_t i = 0; i < n; i++) out[i] = found[i];
    *count = n;
    return COMM_OK;
}
bool comm_adapter_take_mqtt_reply(comm_mqtt_reply_t *out) { return instance().take_mqtt_reply(out); }
size_t comm_adapter_on_rtu_frame(uint64_t now_ms, const uint8_t *frame, size_t length, uint8_t *response,
                                 size_t response_capacity)
{
    return instance().on_rtu_frame(now_ms, frame, length, response, response_capacity);
}
}
