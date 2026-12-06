// MQTT named operations (#70, proposal v1): <prefix>/<entity>/set|read with ack/state replies over the
// Global Memory Register. Telemetry only; no equipment, no production topics.
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "communication_adapter.h"
#include "fixture_types.h"

static int bad = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL mqtt_named_cases.cpp:%d: %s\n", __LINE__, #cond); bad++; } } while (0)

using smarthome::CommunicationAdapter;

static const char *PFX = "bench/hmi";

static gmr_descriptor_t ent(const char *name, gmr_type_t type, uint32_t read, uint32_t write) {
    gmr_descriptor_t d{};
    std::snprintf(d.name, sizeof d.name, "%s", name);
    std::snprintf(d.group, sizeof d.group, "bench");
    std::snprintf(d.owner, sizeof d.owner, "test");
    d.type = type; d.read_mask = read; d.write_mask = write;
    return d;
}

struct Bench {
    gmr_t *reg;
    CommunicationAdapter a;
    const comm_mapping_t *m;
    gmr_handle_t temp = 0, count = 0, ucount = 0, flag = 0, f32 = 0, ro = 0, text = 0, wo = 0, ttl = 0, hidden = 0;
    char topic[COMM_MQTT_REPLY_TOPIC_MAX] = {};
    explicit Bench(const comm_mapping_t *map, const char *prefix = PFX, bool live = true, bool connect = true) : reg(fx_registry(map)), m(map) {
        gmr_descriptor_t d = ent("bench.temp", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
        d.range_enabled = true; d.min = -50.0; d.max = 150.0;
        CHECK(gmr_register(reg, &d, &temp) == GMR_OK);
        d = ent("bench.count", GMR_I32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);  CHECK(gmr_register(reg, &d, &count) == GMR_OK);
        d = ent("bench.ucount", GMR_U32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT); CHECK(gmr_register(reg, &d, &ucount) == GMR_OK);
        d = ent("bench.flag", GMR_BOOL, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);  CHECK(gmr_register(reg, &d, &flag) == GMR_OK);
        d = ent("bench.f32", GMR_F32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);    CHECK(gmr_register(reg, &d, &f32) == GMR_OK);
        d = ent("bench.ro", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL);                      CHECK(gmr_register(reg, &d, &ro) == GMR_OK);
        d = ent("bench.text", GMR_TEXT, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);  CHECK(gmr_register(reg, &d, &text) == GMR_OK);
        d = ent("bench.wo", GMR_F64, GMR_LOCAL, GMR_TRANSPORT);                                  CHECK(gmr_register(reg, &d, &wo) == GMR_OK);
        d = ent("bench.hidden", GMR_F64, GMR_LOCAL, GMR_LOCAL);                                  CHECK(gmr_register(reg, &d, &hidden) == GMR_OK);
        d = ent("bench.ttl", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT); d.max_age_ms = 100;
        CHECK(gmr_register(reg, &d, &ttl) == GMR_OK);
        CHECK(a.set_named_mqtt_prefix(prefix) == COMM_OK);
        comm_config_t c = {COMM_TRANSPORT_MQTT, map, 10000, reg};
        CHECK(a.start(c, 0) == COMM_OK);
        if (connect) a.on_mqtt_connection(0, true);
        if (live) beat(0, "1");
    }
    void beat(uint64_t t, const char *counter) { CHECK(a.on_mqtt_message(t, m->mqtt_heartbeat_topic, (const uint8_t *)counter, std::strlen(counter), false)); }
    // Delivers one request; returns the reply payload ("" when none) and keeps its topic.
    std::string req(uint64_t t, const std::string &entity, const char *verb, const std::string &body, bool retained = false) {
        const std::string tp = std::string(PFX) + "/" + entity + "/" + verb;
        accepted = a.on_mqtt_message(t, tp.c_str(), (const uint8_t *)body.data(), body.size(), retained);
        comm_mqtt_reply_t r;
        if (!a.take_mqtt_reply(&r)) { topic[0] = 0; return ""; }
        std::memcpy(topic, r.topic, sizeof topic);
        CHECK(r.length == std::strlen(r.payload));
        return std::string(r.payload, r.length);
    }
    bool accepted = false;
    uint64_t seq = 0;
    // A set with the next sequence number; returns the reply payload and leaves the used number in `last`.
    std::string last;
    std::string set(uint64_t t, const std::string &entity, const std::string &value) {
        last = std::to_string(++seq);
        return req(t, entity, "set", "v1;" + last + ";" + value);
    }
    // The expected reply uses the sequence number that set() just consumed.
    bool set_ok(uint64_t t, const std::string &entity, const std::string &value) { const std::string r = set(t, entity, value); return r == "v1;" + last + ";ok"; }
    bool set_err(uint64_t t, const std::string &entity, const std::string &value, const char *code) {
        const std::string r = set(t, entity, value);
        return r == "v1;" + last + ";err;" + code;
    }
    gmr_sample_t get(gmr_handle_t h, uint64_t now) const { gmr_sample_t s{}; CHECK(gmr_read(reg, GMR_LOCAL, h, now, &s) == GMR_OK); return s; }
    void seed(gmr_handle_t h, gmr_sample_t s, uint64_t t) { s.quality = GMR_VALID; s.received_ms = t; gmr_update_t u{h, s}; CHECK(gmr_write_batch(reg, GMR_LOCAL, &u, 1) == GMR_OK); }
};

static void disabled_by_default(const comm_mapping_t *m) {
    Bench b(m, "");
    CHECK(b.req(5, "bench.temp", "set", "v1;1;20") == "" && !b.accepted);
    CHECK(b.get(b.temp, 6).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(6).mqtt_named_requests == 0);
    CommunicationAdapter a;
    CHECK(a.set_named_mqtt_prefix("/lead") == COMM_ERR_SETTING && a.set_named_mqtt_prefix("trail/") == COMM_ERR_SETTING);
    CHECK(a.set_named_mqtt_prefix("a//b") == COMM_ERR_SETTING && a.set_named_mqtt_prefix("a/+") == COMM_ERR_SETTING && a.set_named_mqtt_prefix("a#") == COMM_ERR_SETTING);
    CHECK(a.set_named_mqtt_prefix("a b") == COMM_ERR_SETTING && a.set_named_mqtt_prefix("ok/p-1_x") == COMM_OK);
    std::string longp(33, 'a');
    CHECK(a.set_named_mqtt_prefix(longp.c_str()) == COMM_ERR_SETTING);
}

static void set_then_read_every_type(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.set_ok(5, "bench.temp", "21.5") && b.accepted && !std::strcmp(b.topic, "bench/hmi/bench.temp/ack"));
    CHECK(b.get(b.temp, 6).value.f64 == 21.5 && b.get(b.temp, 6).received_ms == 5);
    CHECK(b.req(6, "bench.temp", "read", "v1;r1") == "v1;r1;21.5" && !std::strcmp(b.topic, "bench/hmi/bench.temp/state"));
    // sign boundaries and valid zero
    CHECK(b.set_ok(7, "bench.temp", "0") && b.get(b.temp, 8).quality == GMR_VALID && b.get(b.temp, 8).value.f64 == 0.0);
    CHECK(b.req(8, "bench.temp", "read", "v1;r2") == "v1;r2;0");
    CHECK(b.set_ok(9, "bench.temp", "-50") && b.get(b.temp, 10).value.f64 == -50.0);
    CHECK(b.req(10, "bench.temp", "read", "v1;r3") == "v1;r3;-50");
    CHECK(b.set_ok(11, "bench.temp", "150"));
    // outside the descriptor range: refused, value unchanged
    CHECK(b.set_err(12, "bench.temp", "150.1", "range") && !b.accepted && b.get(b.temp, 13).value.f64 == 150.0);
    CHECK(b.set_err(13, "bench.temp", "-50.1", "range"));
    // integers: exact, with the type's own edges
    CHECK(b.set_ok(14, "bench.count", "-2147483648") && b.get(b.count, 15).value.i32 == INT32_MIN);
    CHECK(b.set_ok(15, "bench.count", "2147483647") && b.get(b.count, 16).value.i32 == INT32_MAX);
    CHECK(b.set_err(16, "bench.count", "2147483648", "range"));
    CHECK(b.set_err(17, "bench.count", "1.5", "range"));
    CHECK(b.req(18, "bench.count", "read", "v1;i5") == "v1;i5;2147483647");
    CHECK(b.set_ok(19, "bench.ucount", "4294967295") && b.req(20, "bench.ucount", "read", "v1;u2") == "v1;u2;4294967295");
    CHECK(b.set_err(21, "bench.ucount", "-1", "range") && b.set_err(22, "bench.ucount", "4294967296", "range"));
    CHECK(b.set_ok(23, "bench.ucount", "0") && b.req(24, "bench.ucount", "read", "v1;u6") == "v1;u6;0");
    CHECK(b.set_ok(25, "bench.flag", "1") && b.get(b.flag, 26).value.boolean == 1);
    CHECK(b.set_ok(26, "bench.flag", "0") && b.req(27, "bench.flag", "read", "v1;b3") == "v1;b3;0");
    CHECK(b.set_err(28, "bench.flag", "2", "range") && b.set_err(29, "bench.flag", "01", "range"));
    CHECK(b.set_ok(30, "bench.f32", "0.5") && b.req(31, "bench.f32", "read", "v1;f2") == "v1;f2;0.5");
    // the grammar is the same in both directions: no exponent, no plus, no leading zero, no spaces, no NaN
    for (const char *bad : {"1e2", "+1", "01", "1.", ".5", " 1", "1 ", "nan", "inf", "-", "--1", "0x10", "1,5"})
        CHECK(b.set_err(32, "bench.count", bad, "range") || b.set_err(32, "bench.temp", bad, "range"));
    const comm_diagnostics_t d = b.a.diagnostics(33);
    CHECK(d.mqtt_named_ok > 0 && d.mqtt_named_errors > 0);
}

// What the formatter prints must parse back to the identical canonical sample, for small and large values too.
static void numbers_round_trip_bit_for_bit(const comm_mapping_t *m) {
    Bench b(m);
    const double f64s[] = {0.1, -0.1, 0.30000000000000004, 123456789.123456789, 1e-5, -1e-7, 1e-30, 1e15, 1e20, 12345678901234567890.0,
                           9007199254740993.0, 2.2250738585072014e-4, 1.0 / 3.0, -2.5, 100.0, 0.0};
    uint64_t t = 10;
    gmr_descriptor_t d = ent("bench.big", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    gmr_handle_t big = 0, big2 = 0;
    CHECK(gmr_register(b.reg, &d, &big) == GMR_OK);
    d = ent("bench.big2", GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    CHECK(gmr_register(b.reg, &d, &big2) == GMR_OK);
    for (double v : f64s) {
        gmr_sample_t s{}; s.type = GMR_F64; s.value.f64 = v;
        b.seed(big, s, t++);
        const std::string text = b.req(t++, "bench.big", "read", "v1;rr");
        CHECK(text.rfind("v1;rr;", 0) == 0 && text.find_first_of("eE+") == std::string::npos && text.size() <= 3 + 2 + 1 + 40);
        const std::string val = text.substr(6);
        CHECK(b.set_ok(t++, "bench.big2", val));
        const gmr_sample_t got = b.get(big2, t);
        CHECK(got.quality == GMR_VALID && std::memcmp(&got.value.f64, &v, sizeof v) == 0);
    }
    const float f32s[] = {0.1f, -0.1f, 16777217.0f, 1e-5f, 3.4028235e38f, 123456.789f, 1.0f / 3.0f};
    d = ent("bench.f32b", GMR_F32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    gmr_handle_t fa = 0, fb = 0;
    CHECK(gmr_register(b.reg, &d, &fa) == GMR_OK);
    d = ent("bench.f32c", GMR_F32, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    CHECK(gmr_register(b.reg, &d, &fb) == GMR_OK);
    for (float v : f32s) {
        gmr_sample_t s{}; s.type = GMR_F32; s.value.f32 = v;
        b.seed(fa, s, t++);
        const std::string text = b.req(t++, "bench.f32b", "read", "v1;rf");
        CHECK(text.rfind("v1;rf;", 0) == 0);
        CHECK(b.set_ok(t++, "bench.f32c", text.substr(6)));
        const gmr_sample_t got = b.get(fb, t);
        CHECK(got.quality == GMR_VALID && std::memcmp(&got.value.f32, &v, sizeof v) == 0);
    }
    // Values with no plain-decimal form within 40 characters are unavailable, never mangled
    const double unrepresentable[] = {1e300, 5e-324, DBL_MAX, 1e-40, -1e41};
    for (double v : unrepresentable) {
        gmr_sample_t s{}; s.type = GMR_F64; s.value.f64 = v;
        b.seed(big, s, t++);
        CHECK(b.req(t++, "bench.big", "read", "v1;ru") == "v1;ru;err;unavailable");
    }
    // a set longer than the grammar allows is a range error
    CHECK(b.set_err(t++, "bench.big2", std::string(41, '9'), "range"));
    CHECK(b.set_err(t++, "bench.big2", "1" + std::string(39, '0') + ".5", "range"));      // 42 characters
}

static void refusals_never_mutate_and_never_ack(const comm_mapping_t *m) {
    Bench b(m);
    gmr_versions_t v0{}; gmr_versions(b.reg, &v0);
    CHECK(b.set_err(5, "bench.nothere", "1", "unknown"));
    CHECK(b.req(5, "bench.nothere", "read", "v1;x2") == "v1;x2;err;unknown");
    CHECK(b.set_err(5, "bench.ro", "1", "denied"));                          // the transport may not write it
    CHECK(b.set_err(5, "bench.hidden", "1", "denied"));                      // the transport may not even see it
    CHECK(b.req(5, "bench.hidden", "read", "v1;x5") == "v1;x5;err;denied");
    CHECK(b.set_err(5, "bench.text", "1", "denied"));                        // text is not part of v1
    CHECK(b.set_err(5, "bench.wo", "1", "denied"));                          // write-only is not supported by named ops
    CHECK(b.req(5, "bench.temp", "read", "v1;x8") == "v1;x8;err;unavailable");    // missing: never a plausible zero
    CHECK(b.req(5, "bench.temp", "set", "v1;100") == "v1;100;err;bad_request");   // set without a value
    CHECK(b.req(5, "bench.temp", "read", "v1;x10;1") == "v1;x10;err;bad_request");// read with a value
    CHECK(b.req(5, "bench.temp", "set", "v1;101;") == "v1;101;err;bad_request");
    CHECK(b.set_err(5, "bench.temp", "abc", "range"));
    CHECK(!b.accepted);
    gmr_versions_t v1{}; gmr_versions(b.reg, &v1);
    CHECK(v1.generation == v0.generation);
    // a request without a usable id gets no reply at all, and writes nothing
    const char *silent[] = {"", "v1", "v1;", "v2;a;1", "v1;;1", "v1;bad id;1", "v1;thisiswaytoolong1;1", "x;a;1"};
    for (const char *p : silent) CHECK(b.req(9, "bench.temp", "set", p) == "");
    CHECK(b.get(b.temp, 10).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(10).mqtt_named_malformed >= 8);
    // a set id must be a plain sequence number (no leading zero, digits only, at most 15)
    CHECK(b.req(9, "bench.temp", "set", "v1;007;1") == "v1;007;err;bad_request");
    CHECK(b.req(9, "bench.temp", "set", "v1;ab;1") == "v1;ab;err;bad_request");
    CHECK(b.req(9, "bench.temp", "set", "v1;1234567890123456;1") == "" || b.req(9, "bench.temp", "set", "v1;1234567890123456;1").find("bad_request") != std::string::npos);
    CHECK(b.get(b.temp, 10).quality == GMR_MISSING);
}

// Only exact request paths are claimed. Everything else under the prefix is left alone (and counted as unknown).
static void only_exact_request_paths_are_named_operations(const comm_mapping_t *m) {
    Bench b(m);
    const char *others[] = {"bench/hmi", "bench/hmi/", "bench/hmi/x", "bench/hmi//set", "bench/hmi/bench.temp", "bench/hmi/bench.temp/ack",
                            "bench/hmi/bench.temp/state", "bench/hmi/bench.temp/set/x", "bench/hmi/a/b/set", "bench/hmi/a+b/set",
                            "bench/hmi/bench.temp/delete", "bench/hmiX/bench.temp/set", "bench/other/bench.temp/set"};
    for (const char *t : others) {
        const uint32_t unknown = b.a.diagnostics(5).mqtt_unknown_topic;
        CHECK(b.a.on_mqtt_message(5, t, (const uint8_t *)"v1;1;7", 6, false) == false);
        comm_mqtt_reply_t r;
        CHECK(!b.a.take_mqtt_reply(&r));
        CHECK(b.a.diagnostics(5).mqtt_unknown_topic == unknown + 1);
    }
    CHECK(b.get(b.temp, 6).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(6).mqtt_named_requests == 0);
}

// Legacy telemetry and heartbeat topics must be disjoint from the named namespace (request AND reply paths).
static void legacy_topics_must_not_overlap_the_prefix(const comm_mapping_t *m) {
    gmr_t *reg = fx_registry(m);
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, reg};
    const char *clash[] = {"test/telemetry/heartbeat", "test/telemetry", "test"};     // the heartbeat topic itself, its parent, a grand parent
    for (const char *p : clash) {
        CommunicationAdapter a;
        CHECK(a.set_named_mqtt_prefix(p) == COMM_OK);
        CHECK(a.start(c, 0) == COMM_ERR_DUPLICATE_ID && !a.running());
    }
    CommunicationAdapter b;                                                            // a signal topic is checked as well
    CHECK(b.set_named_mqtt_prefix("test/telemetry/pv_power") == COMM_OK);
    CHECK(b.start(c, 0) == COMM_ERR_DUPLICATE_ID);
    // a prefix that is merely a string prefix of a legacy topic is not below it
    CommunicationAdapter d;
    CHECK(d.set_named_mqtt_prefix("test/tele") == COMM_OK && d.start(c, 0) == COMM_OK);
    CommunicationAdapter e;
    CHECK(e.set_named_mqtt_prefix("other/ns") == COMM_OK && e.start(c, 0) == COMM_OK);
    // and the feature disabled has no constraint
    CommunicationAdapter f;
    CHECK(f.set_named_mqtt_prefix("") == COMM_OK && f.start(c, 0) == COMM_OK);
    // a reply can therefore never be taken for telemetry: replies only go to <prefix>/<entity>/ack|state
    Bench g(m);
    CHECK(g.set_ok(5, "bench.temp", "1"));
    CHECK(!std::strncmp(g.topic, "bench/hmi/", 10));
}

// An applied write must always be acknowledgeable: the reply topics are checked before anything is written.
static void unanswerable_requests_change_nothing(const comm_mapping_t *m) {
    Bench b(m);
    const std::string longname(80, 'n');                                               // ack topic fits (94), state topic does not (96)
    gmr_descriptor_t d = ent(longname.c_str(), GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    gmr_handle_t h = 0;
    CHECK(gmr_register(b.reg, &d, &h) == GMR_OK);
    gmr_versions_t v0{}; gmr_versions(b.reg, &v0);
    CHECK(b.set(5, longname, "1") == "" && !b.accepted);
    gmr_versions_t v1{}; gmr_versions(b.reg, &v1);
    CHECK(v1.generation == v0.generation && b.get(h, 6).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(6).mqtt_named_malformed == 1 && b.a.diagnostics(6).updates_accepted == 0);
    // one character shorter fits both topics: executed and acknowledged
    const std::string fits(79, 'm');
    d = ent(fits.c_str(), GMR_F64, GMR_LOCAL | GMR_TRANSPORT, GMR_LOCAL | GMR_TRANSPORT);
    gmr_handle_t h2 = 0;
    CHECK(gmr_register(b.reg, &d, &h2) == GMR_OK);
    CHECK(b.set_ok(7, fits, "1") && b.get(h2, 8).value.f64 == 1.0);
}

static void retained_requests_are_ignored(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.req(5, "bench.temp", "set", "v1;1;33", true) == "" && !b.accepted);
    CHECK(b.get(b.temp, 6).quality == GMR_MISSING);
    CHECK(b.a.diagnostics(6).mqtt_named_retained == 1);
    // a retained request does not consume its sequence number
    CHECK(b.req(7, "bench.temp", "set", "v1;1;33") == "v1;1;ok");
}

// Strict sequence: no window, so an old request can never become fresh again.
static void sets_follow_a_strict_sequence_without_a_window(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.req(5, "bench.temp", "set", "v1;5;10") == "v1;5;ok" && b.get(b.temp, 6).received_ms == 5);
    // the same number, and any lower one: replay, nothing executed, the sample is not refreshed
    CHECK(b.req(8, "bench.temp", "set", "v1;5;99") == "v1;5;err;replay" && !b.accepted);
    CHECK(b.req(8, "bench.temp", "set", "v1;4;99") == "v1;4;err;replay");
    CHECK(b.req(8, "bench.temp", "set", "v1;1;99") == "v1;1;err;replay");
    CHECK(b.get(b.temp, 9).value.f64 == 10.0 && b.get(b.temp, 9).received_ms == 5);
    // far more requests than any window could remember: the oldest id is still a replay
    for (uint64_t i = 6; i < 6 + 40; i++) CHECK(b.req(10 + i, "bench.temp", "set", "v1;" + std::to_string(i) + ";" + std::to_string(i)) == "v1;" + std::to_string(i) + ";ok");
    const gmr_sample_t before = b.get(b.temp, 100);
    CHECK(b.req(100, "bench.temp", "set", "v1;5;77") == "v1;5;err;replay" && b.req(100, "bench.temp", "set", "v1;6;77") == "v1;6;err;replay");
    CHECK(b.req(100, "bench.temp", "set", "v1;45;77") == "v1;45;err;replay");
    CHECK(b.get(b.temp, 101).value.f64 == before.value.f64 && b.get(b.temp, 101).received_ms == before.received_ms);
    // the counter is shared by all entities, and a gap is allowed
    CHECK(b.req(110, "bench.count", "set", "v1;1000;7") == "v1;1000;ok");
    CHECK(b.req(111, "bench.temp", "set", "v1;999;7") == "v1;999;err;replay");
    CHECK(b.a.diagnostics(112).mqtt_named_replays == 7);
    // a request refused for another reason still consumes its number: the writer must send a higher one
    CHECK(b.req(112, "bench.ro", "set", "v1;1001;1") == "v1;1001;err;denied");
    CHECK(b.req(113, "bench.temp", "set", "v1;1001;1") == "v1;1001;err;replay");
    // reads are idempotent and are not part of the sequence
    CHECK(b.req(114, "bench.temp", "read", "v1;3") == "v1;3;45");
}

static void writes_need_a_live_session(const comm_mapping_t *m) {
    Bench b(m, PFX, false);
    // connected but no heartbeat yet
    CHECK(b.set_err(5, "bench.temp", "1", "not_ready") && b.get(b.temp, 6).quality == GMR_MISSING);
    b.beat(10, "1");
    CHECK(b.set_ok(11, "bench.temp", "1"));
    // heartbeat timeout: the value goes stale, and a later request is refused
    b.a.tick(10 + 10001);
    CHECK(b.get(b.temp, 11000).quality == GMR_STALE);
    CHECK(b.set_err(11001, "bench.temp", "2", "not_ready") && b.get(b.temp, 11002).quality == GMR_STALE);
    CHECK(b.req(11002, "bench.temp", "read", "v1;n4") == "v1;n4;err;unavailable");  // stale is never a number
    // a heartbeat alone revives nothing; the source must send the value again
    b.beat(11003, "2");
    CHECK(b.get(b.temp, 11004).quality == GMR_STALE);
    CHECK(b.set_ok(11005, "bench.temp", "3") && b.get(b.temp, 11006).quality == GMR_VALID);
}

static void session_and_connection_fencing(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.set_ok(5, "bench.temp", "1"));                                   // seq 1
    // a broker disconnect ends the session: values stale at once, late messages are dropped
    b.a.on_mqtt_connection(6, false);
    CHECK(b.get(b.temp, 7).quality == GMR_STALE);
    CHECK(b.req(8, "bench.temp", "set", "v1;2;2") == "" && !b.accepted && b.get(b.temp, 9).quality == GMR_STALE);
    // a reply that was not yet taken is dropped with the session
    b.a.on_mqtt_connection(10, true);
    b.beat(11, "3");
    const std::string tp = std::string(PFX) + "/bench.temp/set";
    CHECK(b.a.on_mqtt_message(12, tp.c_str(), (const uint8_t *)"v1;3;3", 6, false));    // seq 3 consumed
    b.a.on_mqtt_connection(13, false);
    comm_mqtt_reply_t r;
    CHECK(!b.a.take_mqtt_reply(&r));
    // the sequence survives the reconnect: an old request cannot be replayed into the new session
    b.a.on_mqtt_connection(14, true);
    CHECK(b.req(15, "bench.temp", "set", "v1;3;4") == "v1;3;err;replay");
    CHECK(b.req(15, "bench.temp", "set", "v1;1;4") == "v1;1;err;replay");
    CHECK(b.req(16, "bench.temp", "set", "v1;4;4") == "v1;4;err;not_ready");        // no heartbeat yet in this session
    b.beat(17, "4");
    CHECK(b.req(18, "bench.temp", "set", "v1;4;4") == "v1;4;err;replay");           // 4 was consumed above
    CHECK(b.req(19, "bench.temp", "set", "v1;5;6") == "v1;5;ok");
    // after stop nothing is accepted; a restart begins a new run, the sequence starts again
    CHECK(b.a.stop(30));
    CHECK(b.req(31, "bench.temp", "set", "v1;6;9") == "" && !b.accepted);
    comm_config_t c = {COMM_TRANSPORT_MQTT, m, 10000, b.reg};
    CHECK(b.a.start(c, 40) == COMM_OK);
    b.a.on_mqtt_connection(41, true);
    b.beat(42, "1");
    CHECK(b.req(43, "bench.temp", "set", "v1;1;8") == "v1;1;ok");
}

static void registry_decides_the_ack(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.set_ok(30, "bench.temp", "1"));
    // a clock behind the registry's: refused, counted, never acknowledged
    CHECK(b.set_err(20, "bench.temp", "2", "refused") && !b.accepted);
    comm_diagnostics_t d = b.a.diagnostics(31);
    CHECK(d.gmr_write_failures == 1 && d.gmr_last_result == GMR_OUT_OF_ORDER && d.updates_rejected == 1);
    CHECK(b.get(b.temp, 31).value.f64 == 1.0 && b.get(b.temp, 31).received_ms == 30);
    // a legacy-fed entity (bound by the adapter mapping) has one producer path
    const std::string legacy = std::string(m->signals[0].group) + "." + m->signals[0].id;
    gmr_handle_t lh = 0;
    CHECK(gmr_find(b.reg, GMR_TRANSPORT, legacy.c_str(), &lh) == GMR_OK);
    CHECK(b.set_err(32, legacy, "1", "denied") && !b.accepted);
}

static void reads_follow_the_registry(const comm_mapping_t *m) {
    Bench b(m);
    gmr_sample_t s{}; s.type = GMR_F64; s.value.f64 = 7.25;
    b.seed(b.ro, s, 5);
    CHECK(b.req(6, "bench.ro", "read", "v1;q1") == "v1;q1;7.25");
    // no heartbeat is needed to read, but only a valid value is returned
    s.value.f64 = 1.0; b.seed(b.ttl, s, 10);
    CHECK(b.req(50, "bench.ttl", "read", "v1;q2") == "v1;q2;1");
    CHECK(b.req(111, "bench.ttl", "read", "v1;q3") == "v1;q3;err;unavailable");    // past its own age: stale
    s.value.f64 = 0.1; b.seed(b.ro, s, 130);
    CHECK(b.req(131, "bench.ro", "read", "v1;q5") == "v1;q5;0.1");                  // shortest exact decimal
    s.value.f64 = -0.0; b.seed(b.ro, s, 140);
    const std::string z = b.req(141, "bench.ro", "read", "v1;q6");
    CHECK(z == "v1;q6;-0" || z == "v1;q6;0");
}

// No echo loop (#17): a broker that returns our own publications (a wildcard subscription on the prefix, a bridge) must
// never turn a reply into a request, a state or telemetry. Every reply the adapter produces is fed back verbatim, also
// retained and also after a reconnect, and must change nothing: no value, no sequence number, no counter, no new reply.
static void a_reply_fed_back_is_never_input(const comm_mapping_t *m) {
    Bench b(m);
    CHECK(b.set_ok(5, "bench.temp", "21.5"));
    const std::string ack_topic = b.topic;                                             // <prefix>/<entity>/ack
    const std::string ack_payload = "v1;" + b.last + ";ok";
    CHECK(b.req(6, "bench.temp", "read", "v1;r1") == "v1;r1;21.5");
    const std::string state_topic = b.topic, state_payload = "v1;r1;21.5";             // <prefix>/<entity>/state
    CHECK(ack_topic == "bench/hmi/bench.temp/ack" && state_topic == "bench/hmi/bench.temp/state");
    const comm_diagnostics_t before = b.a.diagnostics(7);
    const gmr_sample_t value = b.get(b.temp, 7);
    const uint64_t seq_before = b.seq;

    struct Echo { const std::string &topic, &payload; } echoes[] = {{ack_topic, ack_payload}, {state_topic, state_payload}};
    for (int round = 0; round < 3; round++) {                                          // a loop would grow, so repeat it
        for (const Echo &e : echoes) {
            for (bool retained : {false, true}) {
                CHECK(!b.a.on_mqtt_message(8 + round, e.topic.c_str(), (const uint8_t *)e.payload.data(), e.payload.size(), retained));
                comm_mqtt_reply_t r;
                CHECK(!b.a.take_mqtt_reply(&r));                                       // an echo is never answered
            }
        }
    }
    const comm_diagnostics_t after = b.a.diagnostics(7);
    CHECK(after.mqtt_named_requests == before.mqtt_named_requests && after.mqtt_named_ok == before.mqtt_named_ok);
    CHECK(after.mqtt_named_errors == before.mqtt_named_errors && after.mqtt_named_replays == before.mqtt_named_replays);
    CHECK(after.updates_accepted == before.updates_accepted);
    const gmr_sample_t now = b.get(b.temp, 7);
    CHECK(now.value.f64 == value.value.f64 && now.received_ms == value.received_ms && now.quality == value.quality);
    // The next set still gets the next number: the echoes consumed none and the same ack is not a replay of anything.
    CHECK(b.set_ok(9, "bench.temp", "22.5") && b.seq == seq_before + 1);
    // And an ack payload sent to the REQUEST path is refused: it executes nothing and never reads as an acknowledgement.
    const double written = b.get(b.temp, 10).value.f64;
    const std::string refused = b.req(10, "bench.temp", "set", ack_payload);
    CHECK(!b.accepted && refused.find(";ok") == std::string::npos);
    CHECK(b.get(b.temp, 10).value.f64 == written);
}

int run_mqtt_named_cases(const comm_mapping_t *m) {
    bad = 0;
    disabled_by_default(m);
    set_then_read_every_type(m);
    numbers_round_trip_bit_for_bit(m);
    refusals_never_mutate_and_never_ack(m);
    only_exact_request_paths_are_named_operations(m);
    legacy_topics_must_not_overlap_the_prefix(m);
    unanswerable_requests_change_nothing(m);
    retained_requests_are_ignored(m);
    sets_follow_a_strict_sequence_without_a_window(m);
    writes_need_a_live_session(m);
    session_and_connection_fencing(m);
    registry_decides_the_ack(m);
    reads_follow_the_registry(m);
    a_reply_fed_back_is_never_input(m);
    return bad;
}
