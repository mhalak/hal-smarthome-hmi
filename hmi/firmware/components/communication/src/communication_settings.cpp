#include "communication_settings.h"
#include "communication_core.h"
#include "communication_mqtt_named.h"

#include <stdio.h>
#include <string.h>

namespace {

const uint32_t kDefaultHeartbeatMs = 30000;   /* matches the energy contract's stale_after_s of 30 */
const uint32_t kBauds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};

/* Digits only: no sign, space, exponent or hex, at most 10 digits, within [0, max]. */
bool parse_uint(const char *s, uint64_t max, uint64_t *out)
{
    if (!s[0] || strlen(s) > 10) return false;
    uint64_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return false;
        v = v * 10 + (uint64_t)(*p - '0');
    }
    if (v > max) return false;
    *out = v;
    return true;
}

/* Exact topics only: printable ASCII, no MQTT wildcards. */
bool topic_ok(const char *t)
{
    if (!t[0]) return false;
    for (const char *p = t; *p; p++)
        if (*p < 0x21 || *p > 0x7E || *p == '#' || *p == '+') return false;
    return true;
}

enum Fetch { kAbsent, kPresent, kBad };

/* A present-but-empty value is malformed, as is one the getter could not deliver whole. */
Fetch fetch(comm_kv_get_fn get, void *ctx, const char *key, char *buf, size_t cap)
{
    buf[0] = 0;
    const comm_kv_result_t r = get(ctx, key, buf, cap);
    if (r == COMM_KV_ABSENT) return kAbsent;
    if (r != COMM_KV_OK) return kBad;
    return buf[0] ? kPresent : kBad;
}

comm_error_t load_rtu(comm_settings_t *out, comm_kv_get_fn get, void *ctx)
{
    char v[32];
    uint64_t n;
    Fetch f = fetch(get, ctx, "rtu_slave", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 255, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) out->mapping.rtu_slave_address = (uint8_t)n;
    f = fetch(get, ctx, "rtu_base", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 65535, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) out->mapping.rtu_bank_base = (int32_t)n;
    f = fetch(get, ctx, "rtu_energy_v", v, sizeof v);
    if (f == kBad) return COMM_ERR_SETTING;
    if (f == kPresent) {
        if (!strcmp(v, "2")) out->mapping.rtu_commit_offset = smarthome::detail::kEnergyV2Commit;
        else if (strcmp(v, "1")) return COMM_ERR_SETTING;
    }
    f = fetch(get, ctx, "rtu_dir", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 65535, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) out->rtu_directory_base = (int32_t)n;
    f = fetch(get, ctx, "rtu_mbox", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 65535, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) out->rtu_mailbox_base = (int32_t)n;
    f = fetch(get, ctx, "rtu_baud", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 4294967295ull, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) {
        bool known = false;
        for (uint32_t b : kBauds) known = known || b == n;
        if (!known) return COMM_ERR_SETTING;
        out->rtu_baud = (uint32_t)n;
    }
    f = fetch(get, ctx, "rtu_par", v, sizeof v);
    if (f == kBad) return COMM_ERR_SETTING;
    if (f == kPresent) {
        if (!strcmp(v, "none")) out->rtu_parity = COMM_PARITY_NONE;
        else if (!strcmp(v, "even")) out->rtu_parity = COMM_PARITY_EVEN;
        else if (!strcmp(v, "odd")) out->rtu_parity = COMM_PARITY_ODD;
        else return COMM_ERR_SETTING;
    }
    return COMM_OK;
}

comm_error_t load_topic(comm_kv_get_fn get, void *ctx, const char *key, char *dest, const char **slot)
{
    const Fetch f = fetch(get, ctx, key, dest, COMM_TOPIC_MAX);
    if (f == kBad) return COMM_ERR_SETTING;
    if (f == kAbsent) { *slot = nullptr; return COMM_OK; }
    if (!topic_ok(dest)) return COMM_ERR_SETTING;
    *slot = dest;
    return COMM_OK;
}

bool host_port_ok(const char *p)
{
    const char *host = p;
    while (*p && *p != ':') {
        const bool ok = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '-';
        if (!ok) return false;
        p++;
    }
    if (p == host) return false;
    if (*p == ':') {
        uint64_t port;
        if (!parse_uint(p + 1, 65535, &port) || port == 0) return false;
    }
    return true;
}

/* mqtt:// or mqtts:// host[:port] and nothing else: credentials never belong in the URI. */
bool uri_ok(const char *u)
{
    if (!strncmp(u, "mqtt://", 7)) return host_port_ok(u + 7);
    if (!strncmp(u, "mqtts://", 8)) return host_port_ok(u + 8);
    return false;
}

bool client_id_ok(const char *c)
{
    for (const char *p = c; *p; p++) {
        const bool ok = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-';
        if (!ok) return false;
    }
    return true;
}

bool printable(const char *s)
{
    for (const char *p = s; *p; p++)
        if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7E) return false;
    return true;
}

/* Network assignment for the MQTT transport. Nothing here is logged or exposed. */
comm_error_t load_network(comm_network_t *net, comm_kv_get_fn get, void *ctx)
{
    Fetch f = fetch(get, ctx, "wifi_ssid", net->wifi_ssid, sizeof net->wifi_ssid);
    if (f == kBad) return COMM_ERR_SETTING;
    f = fetch(get, ctx, "wifi_pass", net->wifi_pass, sizeof net->wifi_pass);
    if (f == kBad || (f == kPresent && (strlen(net->wifi_pass) < 8 || !printable(net->wifi_pass)))) return COMM_ERR_SETTING;
    f = fetch(get, ctx, "mqtt_uri", net->mqtt_uri, sizeof net->mqtt_uri);
    if (f == kBad || (f == kPresent && !uri_ok(net->mqtt_uri))) return COMM_ERR_SETTING;
    f = fetch(get, ctx, "mqtt_user", net->mqtt_user, sizeof net->mqtt_user);
    if (f == kBad) return COMM_ERR_SETTING;
    f = fetch(get, ctx, "mqtt_pass", net->mqtt_pass, sizeof net->mqtt_pass);
    if (f == kBad || (f == kPresent && !net->mqtt_user[0])) return COMM_ERR_SETTING;
    f = fetch(get, ctx, "mqtt_cid", net->mqtt_client_id, sizeof net->mqtt_client_id);
    if (f == kBad || (f == kPresent && !client_id_ok(net->mqtt_client_id))) return COMM_ERR_SETTING;
    return COMM_OK;
}

}  // namespace

extern "C" comm_error_t comm_network_validate(const comm_network_t *net)
{
    return net && net->wifi_ssid[0] && uri_ok(net->mqtt_uri) ? COMM_OK : COMM_ERR_NETWORK;
}

static comm_error_t load_settings(comm_settings_t *out, comm_kv_get_fn get, void *ctx, bool live_mqtt)
{
    memset(out, 0, sizeof *out);
    out->rtu_directory_base = -1;
    out->rtu_mailbox_base = -1;
    const comm_mapping_t *base = comm_production_mapping();
    memcpy(out->signals, base->signals, sizeof(comm_signal_def_t) * base->signal_count);
    out->mapping = *base;
    out->mapping.name = "runtime";
    out->mapping.signals = out->signals;
    out->mapping.mqtt_heartbeat_topic = nullptr;
    out->config.mapping = &out->mapping;
    out->config.transport = COMM_TRANSPORT_MODBUS_RTU;
    out->config.heartbeat_timeout_ms = kDefaultHeartbeatMs;

    char v[32];
    uint64_t n;
    Fetch f = fetch(get, ctx, "transport", v, sizeof v);
    if (f == kBad) return COMM_ERR_TRANSPORT_NAME;
    if (f == kPresent) {
        const comm_error_t e = comm_parse_transport(v, &out->config.transport);
        if (e != COMM_OK) return e;
    }
    f = fetch(get, ctx, "hb_ms", v, sizeof v);
    if (f == kBad || (f == kPresent && !parse_uint(v, 4294967295ull, &n))) return COMM_ERR_SETTING;
    if (f == kPresent) out->config.heartbeat_timeout_ms = (uint32_t)n;

    if (live_mqtt && out->config.transport != COMM_TRANSPORT_MQTT) return COMM_ERR_SETTING;
    if (out->config.transport == COMM_TRANSPORT_MODBUS_RTU) {
        const comm_error_t e = load_rtu(out, get, ctx);
        if (e != COMM_OK) return e;
        /* The serial line is part of the assignment even though the adapter does not use it. */
        if (out->rtu_baud == 0 || out->rtu_parity == COMM_PARITY_UNSET) return COMM_ERR_UNASSIGNED_RTU;
    } else {
        comm_error_t e = load_topic(get, ctx, "t_energy", out->energy_topic, &out->mapping.mqtt_energy_topic);
        if (e != COMM_OK) return e;
        /* Live telemetry has one topic (#104): the per-signal and heartbeat keys are not read there. */
        if (!live_mqtt) {
            e = load_topic(get, ctx, "t_hb", out->heartbeat_topic, &out->mapping.mqtt_heartbeat_topic);
            if (e != COMM_OK) return e;
            for (int i = 0; i < out->mapping.signal_count; i++) {
                char key[16];                              /* "t" + any int + NUL: no truncation whatever the count */
                snprintf(key, sizeof key, "t%d", i);
                e = load_topic(get, ctx, key, out->topics[i], &out->signals[i].mqtt_topic);
                if (e != COMM_OK) return e;
            }
        }
        e = load_network(&out->net, get, ctx);
        if (e != COMM_OK) return e;
        char pfx[40];
        const Fetch pf = fetch(get, ctx, "mqtt_prefix", pfx, sizeof pfx);
        if (pf == kBad || (pf == kPresent && !smarthome::detail::NamedMqtt::prefix_valid(pfx))) return COMM_ERR_SETTING;
        if (pf == kPresent) strcpy(out->named_prefix, pfx);
    }
    return smarthome::detail::validate_config(out->config, live_mqtt);
}

extern "C" comm_error_t comm_settings_load(comm_settings_t *out, comm_kv_get_fn get, void *ctx)
{
    return load_settings(out, get, ctx, false);
}

extern "C" comm_error_t comm_settings_load_live_mqtt(comm_settings_t *out, comm_kv_get_fn get, void *ctx)
{
    const comm_error_t result = load_settings(out, get, ctx, true);
    return result == COMM_OK ? comm_live_mqtt_validate(out) : result;
}

extern "C" comm_error_t comm_settings_load_live(comm_settings_t *out, comm_kv_get_fn get, void *ctx)
{
    char name[16];
    comm_transport_t source;
    if (!get || !out || fetch(get,ctx,"transport",name,sizeof name)!=kPresent ||
        comm_parse_transport(name,&source)!=COMM_OK) return COMM_ERR_TRANSPORT_NAME;
    if (source==COMM_TRANSPORT_MQTT) return comm_settings_load_live_mqtt(out,get,ctx);
    const comm_error_t result=comm_settings_load(out,get,ctx);
    if (result!=COMM_OK) return result;
    if (out->config.transport!=source || out->mapping.rtu_bank_base!=1000 ||
        out->rtu_directory_base>=0 || out->rtu_mailbox_base>=0) return COMM_ERR_SETTING;
    return COMM_OK;
}

extern "C" comm_error_t comm_live_mqtt_validate(const comm_settings_t *settings)
{
    if (!settings || settings->config.transport != COMM_TRANSPORT_MQTT ||
        settings->named_prefix[0]) return COMM_ERR_SETTING;
    if (comm_network_validate(&settings->net) != COMM_OK ||
        (!settings->net.mqtt_user[0] && settings->net.mqtt_pass[0])) return COMM_ERR_NETWORK;
    return COMM_OK;
}
