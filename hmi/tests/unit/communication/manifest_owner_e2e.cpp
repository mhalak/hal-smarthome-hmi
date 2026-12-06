// Host-only composition exercise (#22/#27): real ingress, staged handoff,
// durable configuration owner and dynamic registry; synthetic authority and addresses.
#include "communication_adapter.h"
#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "fixture_types.h"
#include "hmi_climate_schema.h"
#include "hmi_manifest_wire.h"
#include "test_manifest_owner.h"
#include "climate_gmr.h"
#include "gmr_explorer_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace smarthome;
namespace {
constexpr int mailbox = 3000;
constexpr size_t capacity = 64;
constexpr char prefix[] = "test/hmi";
struct Store {
    uint8_t bytes[4096]{};
    size_t length = 0;
    unsigned writes = 0;
    bool fail = false;
};
hmi_storage_result_t read_record(void *ctx, const char *, const char *, uint8_t *out, size_t cap, size_t *n) {
    auto &s = *static_cast<Store *>(ctx);
    if (!s.length) return HMI_STORAGE_NOT_FOUND;
    *n = s.length;
    if (cap < s.length) return HMI_STORAGE_BUFFER_TOO_SMALL;
    std::memcpy(out, s.bytes, s.length);
    return HMI_STORAGE_OK;
}
hmi_storage_result_t commit_record(void *ctx, const char *, const char *, const uint8_t *data, size_t n) {
    auto &s = *static_cast<Store *>(ctx);
    if (s.fail) return HMI_STORAGE_UNAVAILABLE;
    assert(n <= sizeof s.bytes);
    std::memcpy(s.bytes, data, n); s.length = n; ++s.writes;
    return HMI_STORAGE_OK;
}
uint32_t crc32(const std::string &bytes) {
    uint32_t c = 0xffffffff;
    for (unsigned char b : bytes) {
        c ^= b;
        for (int i = 0; i < 8; ++i) c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0);
    }
    return ~c;
}
size_t seal(uint8_t *f, size_t n) {
    uint16_t c = 0xffff;
    for (size_t i = 0; i < n; ++i) {
        c ^= f[i];
        for (int b = 0; b < 8; ++b) c = uint16_t((c >> 1) ^ ((c & 1) ? 0xa001 : 0));
    }
    f[n++] = uint8_t(c); f[n++] = uint8_t(c >> 8); return n;
}
std::string hex(const std::string &bytes) {
    std::string result;
    for (unsigned char b : bytes) {
        result += "0123456789abcdef"[b >> 4]; result += "0123456789abcdef"[b & 15];
    }
    return result;
}
struct Authority { uint32_t principal = 73; };
uint32_t principal_of(void *c, comm_transport_t) { return static_cast<Authority *>(c)->principal; }
bool authorize(void *c, ManifestOp, uint32_t p) { return p && p == static_cast<Authority *>(c)->principal; }

struct System {
    const comm_mapping_t *mapping = fx_mapping();
    const gmr_collection_schema_t *schema = hmi_climate_schema(false);
    gmr_t *registry = gmr_create(capacity);
    hmi_storage_port_t port;
    hmi_record_store_t store;
    test_manifest_owner_t composition{};
    hmi_gmr_config_t *owner = nullptr;
    Authority authority;
    CommunicationAdapter adapter;
    comm_transport_t transport;
    climate_gmr_poll_state_t poll{};
    climate_gmr_snapshot_t climate{};
    climate_gmr_workspace_t workspace{};
    gmr_explorer_t explorer{};
    System(Store &s, comm_transport_t t) :
        port{&s, read_record, commit_record}, store{&port, "test", "manifest", sizeof s.bytes}, transport(t) {
        assert(registry && comm_gmr_register_mapping(registry, mapping, 1) == GMR_OK);
        comm_span_t spans[3]{}; size_t n = 0;
        assert(comm_rtu_reserved_spans_v2(mapping, -1, capacity, mailbox, spans, 3, &n) == COMM_OK && n == 2);
        const gmr_ledger_config_t overlapping{8, 32, mailbox, GMR_LEDGER_TEXT_WORDS};
        assert(!test_manifest_owner_boot(&composition, registry, mapping->signal_count, &overlapping, spans, n, &store));
        const gmr_ledger_config_t range{8, 32, 10000, GMR_LEDGER_TEXT_WORDS};
        assert(test_manifest_owner_boot(&composition, registry, mapping->signal_count, &range, spans, n, &store));
        owner = composition.config;
        assert(adapter.set_named_mqtt_prefix(prefix) == COMM_OK);
        assert(adapter.set_rtu_manifest_mailbox_base(mailbox) == COMM_OK);
        ManifestAuthority auth{principal_of, authorize, &authority};
        assert(adapter.set_manifest_authority(&auth) == COMM_OK);
        assert(adapter.set_manifest_active_revision(hmi_gmr_config_revision(owner)));
        assert(adapter.start({transport, mapping, 10000, registry}, 0) == COMM_OK);
        if (transport == COMM_TRANSPORT_MQTT) adapter.on_mqtt_connection(0, true);
    }
    ~System() { assert(adapter.stop(1)); hmi_gmr_config_destroy(owner); gmr_destroy(registry); }
    std::string reply() {
        if (transport == COMM_TRANSPORT_MQTT) {
            comm_mqtt_reply_t r{};
            if (!adapter.take_mqtt_reply(&r)) return "";
            assert(std::string(r.topic) == std::string(prefix) + "/_mgmt/manifest/reply");
            return std::string(r.payload, r.length);
        }
        uint8_t f[8] = {mapping->rtu_slave_address, 3, uint8_t((mailbox+50)>>8), uint8_t(mailbox+50), 0, 33};
        uint8_t response[80]{};
        const size_t n = adapter.on_rtu_frame(0, f, seal(f, 6), response, sizeof response);
        if (n == 5 && response[1] == 0x83) return "<denied>";
        assert(n == 71 && response[1] == 3 && response[2] == 66);
        const size_t length = size_t(response[3])*256 + response[4];
        assert(length <= 64);
        return std::string(reinterpret_cast<char *>(response+5), length);
    }
    std::string request(int op, const std::string &body) {
        if (transport == COMM_TRANSPORT_MQTT) {
            const char *steps[] = {"", "begin", "chunk", "commit", "abort"};
            const std::string topic = std::string(prefix) + "/_mgmt/manifest/" + steps[op];
            (void)adapter.on_mqtt_message(0, topic.c_str(), reinterpret_cast<const uint8_t *>(body.data()), body.size(), false);
        } else {
            assert(body.size() <= 96);
            uint8_t f[109] = {mapping->rtu_slave_address, 16, uint8_t(mailbox>>8), uint8_t(mailbox), 0, 50, 100, 0, uint8_t(op)};
            std::memcpy(f+9, body.data(), body.size()); f[106] = uint8_t(body.size());
            uint8_t response[16]{};
            assert(adapter.on_rtu_frame(0, f, seal(f, 107), response, sizeof response) == 8);
        }
        return reply();
    }
    std::string begin(unsigned sid, unsigned rev, const std::string &body) {
        char buffer[96];
        std::snprintf(buffer, sizeof buffer, "v1;%u;%u;%zu;%08x", sid, rev, body.size(), unsigned(crc32(body)));
        return request(1, buffer);
    }
    void deliver(unsigned sid, unsigned rev, const std::string &body) {
        const auto id = std::to_string(sid);
        assert(begin(sid, rev, body) == "v1;"+id+";begin;ok");
        for (size_t off=0; off<body.size(); off+=24)
            assert(request(2, "v1;"+id+";"+std::to_string(off)+";"+hex(body.substr(off,24))) == "v1;"+id+";chunk;ok");
        assert(request(3, "v1;"+id) == "v1;"+id+";commit;ok");
    }
    hmi_gmr_config_status_t apply(unsigned sid, unsigned rev, const std::string &body) {
        ManifestJob job;
        assert(adapter.claim_manifest(0, &job) && job.session == sid && job.revision == rev && job.principal == authority.principal);
        assert(job.length == body.size() && !std::memcmp(job.data, body.data(), job.length));
        const auto result = test_manifest_owner_apply(&composition, job.revision, job.data, job.length);
        assert(adapter.finish_manifest(0, job, result == HMI_GMR_CONFIG_OK ? 0 : 1));
        assert(reply() == "v1;"+std::to_string(sid)+(result == HMI_GMR_CONFIG_OK ? ";applied;ok" : ";applied;err;apply_failed"));
        assert(!adapter.claim_manifest(0, &job));
        return result;
    }
    void write_temperature(const gmr_descriptor_t &d) {
        assert(d.type == GMR_F32 && d.modbus_mapped && d.modbus_words == 2);
        if (transport == COMM_TRANSPORT_MQTT) {
            const uint8_t hb[] = {'1'};
            assert(adapter.on_mqtt_message(0, mapping->mqtt_heartbeat_topic, hb, sizeof hb, false));
            const std::string topic = std::string(prefix) + "/" + d.name + "/set";
            const uint8_t body[] = {'v','1',';','1',';','2','1','.','5'};
            assert(adapter.on_mqtt_message(0, topic.c_str(), body, sizeof body, false));
            comm_mqtt_reply_t ack{};
            assert(adapter.take_mqtt_reply(&ack) && std::string(ack.payload) == "v1;1;ok");
        } else {
            uint8_t hb[8] = {mapping->rtu_slave_address, 6, uint8_t((mapping->rtu_bank_base+1)>>8),
                             uint8_t(mapping->rtu_bank_base+1), 0, 1};
            uint8_t response[16]{};
            assert(adapter.on_rtu_frame(0, hb, seal(hb,6), response, sizeof response) == 8);
            float v = 21.5f; uint32_t bits = 0; std::memcpy(&bits,&v,sizeof bits);
            uint8_t f[13] = {mapping->rtu_slave_address, 16, uint8_t(d.modbus_address>>8),
                             uint8_t(d.modbus_address), 0, 2, 4, uint8_t(bits>>24), uint8_t(bits>>16),
                             uint8_t(bits>>8), uint8_t(bits)};
            assert(adapter.on_rtu_frame(0, f, seal(f,11), response, sizeof response) == 8);
        }
        gmr_sample_t sample{};
        assert(gmr_read(registry,GMR_LOCAL,d.handle,0,&sample) == GMR_OK &&
               sample.quality == GMR_VALID && sample.value.f32 == 21.5f);
    }
    gmr_descriptor_t descriptor(const char *name) {
        gmr_handle_t h = 0; gmr_descriptor_t d{};
        assert(gmr_find(registry,GMR_LOCAL,name,&h) == GMR_OK);
        assert(gmr_describe(registry,GMR_LOCAL,h,&d) == GMR_OK);
        return d;
    }
    bool refresh_climate(uint64_t now = 0) {
        return climate_gmr_poll(&poll, owner, registry, true, now, &workspace, &climate, nullptr);
    }
    const indoor_zone_t &zone(const char *id) {
        for (size_t i=0; i<climate.count; ++i)
            if (!std::strcmp(climate.zones[i].id,id)) return climate.zones[i];
        assert(false && "zone is absent from the shared dashboard snapshot");
        return climate.zones[0];
    }
    void explore(const char *name, gmr_quality_t quality, float value = 0, uint64_t now = 0) {
        assert(gmr_explorer_query(&explorer,name,false));
        assert(gmr_explorer_refresh(&explorer,registry,now) == GMR_OK);
        assert(explorer.page.written == 1 && explorer.page.total_matches == 1);
        const auto &row = explorer.rows[0];
        assert(!std::strcmp(row.descriptor.name,name) && row.sample.quality == quality);
        if (quality == GMR_VALID) assert(row.sample.value.f32 == value);
    }
    void missing(const char *name) {
        gmr_handle_t h = 0;
        assert(gmr_find(registry,GMR_LOCAL,name,&h) == GMR_NOT_FOUND);
    }
};

void run(comm_transport_t transport) {
    Store store;
    const std::string initial = "S;climate.zones;1\nI;a;Zone A;floor=Ground\nI;b;Zone B;floor=Upper\n";
    const std::string updated = "S;climate.zones;1\nI;b;Renamed B;floor=Upper\nI;c;Zone C;floor=Ground\n";
    const std::string invalid = "S;climate.zones;2\n";
    constexpr char a[] = "climate.zones.a.temperature", b[] = "climate.zones.b.temperature", c[] = "climate.zones.c.temperature";
    gmr_descriptor_t kept{}, removed{}, added{};
    {
        System s(store,transport);
        assert(hmi_gmr_config_revision(s.owner) == 0);
        assert(s.refresh_climate() && s.climate.count == 0);
        assert(!s.refresh_climate());
        s.deliver(1,1,initial);
        // Transport commit only means staged: no persistent write or registry mutation yet.
        assert(store.writes == 0 && hmi_gmr_config_revision(s.owner) == 0); s.missing(a);
        assert(s.apply(1,1,initial) == HMI_GMR_CONFIG_OK && store.writes == 1);
        removed = s.descriptor(a); kept = s.descriptor(b);
        assert(s.refresh_climate() && s.climate.manifest_revision == 1 && s.climate.count == 2);
        assert(!std::strcmp(s.zone("a").name,"Zone A") && !std::strcmp(s.zone("b").floor,"Upper"));
        assert(s.zone("a").temperature.state == HVAC_MISSING);
        s.explore(a,GMR_MISSING);
        s.deliver(2,2,invalid);
        assert(s.apply(2,2,invalid) == HMI_GMR_CONFIG_REJECTED);
        assert(store.writes == 1 && hmi_gmr_config_revision(s.owner) == 1);
        s.deliver(3,2,updated); store.fail = true;
        assert(s.apply(3,2,updated) == HMI_GMR_CONFIG_STORAGE_OLD);
        assert(store.writes == 1 && hmi_gmr_config_revision(s.owner) == 1);
        assert(s.descriptor(a).handle == removed.handle); s.missing(c);
        assert(!s.refresh_climate() && s.climate.manifest_revision == 1 && s.climate.count == 2);
        assert(!std::strcmp(s.zone("b").name,"Zone B"));
        store.fail = false; s.deliver(4,2,updated);
        assert(s.apply(4,2,updated) == HMI_GMR_CONFIG_OK && store.writes == 2);
        const auto renamed = s.descriptor(b); added = s.descriptor(c);
        assert(renamed.handle == kept.handle && renamed.modbus_address == kept.modbus_address);
        assert(std::string(renamed.display_name) == "Renamed B / temperature");
        assert(added.handle != removed.handle && added.modbus_address != removed.modbus_address);
        s.missing(a);
        assert(s.refresh_climate() && s.climate.manifest_revision == 2 && s.climate.count == 2);
        assert(!std::strcmp(s.zone("b").name,"Renamed B") && !std::strcmp(s.zone("c").floor,"Ground"));
        assert(s.zone("c").temperature.state == HVAC_MISSING);
        assert(gmr_explorer_query(&s.explorer,a,false) && gmr_explorer_refresh(&s.explorer,s.registry,0) == GMR_OK);
        assert(s.explorer.page.total_matches == 0);
        s.write_temperature(added); // Real telemetry reaches the newly activated entity.
        assert(s.refresh_climate() && s.zone("c").temperature.state == HVAC_VALID && s.zone("c").temperature.value == 21.5);
        s.explore(c,GMR_VALID,21.5f);
        assert(!s.refresh_climate());
        assert(s.begin(5,2,updated) == "v1;5;begin;err;stale");
    }
    {
        System reboot(store,transport);
        assert(hmi_gmr_config_revision(reboot.owner) == 2 && store.writes == 2);
        assert(reboot.descriptor(b).handle == kept.handle && reboot.descriptor(c).modbus_address == added.modbus_address);
        reboot.missing(a);
        assert(reboot.refresh_climate() && reboot.climate.count == 2 && reboot.climate.manifest_revision == 2);
        assert(!std::strcmp(reboot.zone("b").name,"Renamed B"));
        assert(reboot.zone("c").temperature.state == HVAC_MISSING);
        reboot.explore(c,GMR_MISSING);
        gmr_sample_t sample{};
        assert(gmr_read(reboot.registry,GMR_LOCAL,added.handle,0,&sample) == GMR_OK && sample.quality == GMR_MISSING);
        assert(reboot.begin(6,2,updated) == "v1;6;begin;err;stale");
    }
}
}
int main() {
    run(COMM_TRANSPORT_MODBUS_RTU);
    run(COMM_TRANSPORT_MQTT);
    std::puts("Manifest owner handoff: both real transports, persistent activation, rollback, tombstone, shared Climate/Explorer views and cold restart passed.");
}
