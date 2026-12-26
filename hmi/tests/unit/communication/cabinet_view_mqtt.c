/* Test both profiles with a fake clock, lock and in-memory broker. No equipment control. */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "gmr_data.h"
#include "comm_link_stats.h"
static comm_rx_stats_t s_rx = {.peak_ms=-1};
static comm_link_history_t s_history;
#include "cabinet_wire.h"
#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "communication_mqtt_session.h"
#include "communication_presence.h"
#include "communication_water.h"

typedef enum {
    MQTT_EVENT_CONNECTED, MQTT_EVENT_SUBSCRIBED, MQTT_EVENT_DATA,
    MQTT_EVENT_ERROR, MQTT_EVENT_DISCONNECTED, MQTT_USER_EVENT
} esp_mqtt_event_id_t;
typedef void *esp_event_base_t;
typedef void *esp_mqtt_client_handle_t;
typedef struct {
    struct { int error_type, esp_transport_sock_errno; } *error_handle;
    void *client;
    int event_id, msg_id, topic_len, data_len, current_data_offset, total_data_len;
    const char *topic, *data;
    bool retain;
} esp_mqtt_event_t, *esp_mqtt_event_handle_t;
enum { ESP_OK = 0, MQTT_ERROR_TYPE_TCP_TRANSPORT = 1 };
static unsigned signal_reads, samples_read, feedback_reads, feedback_samples, feedback_frames;
gmr_result_t observed_signal_read(gmr_t *r, gmr_actor_t actor, const gmr_handle_t *handles, size_t count,
                                  uint64_t now, gmr_sample_t *out, gmr_versions_t *versions)
{
    if (actor == GMR_TRANSPORT) {
        ++signal_reads;
        samples_read += (unsigned)count;
    }
    return gmr_read_batch(r, actor, handles, count, now, out, versions);
}
static uint64_t now_ms, s_next_rssi_ms;
static bool s_wifi_ready = true, locked;
static uint32_t s_wifi_generation;
static int s_rssi;
static atomic_bool s_broker_connected;
static comm_mqtt_session_t s_session;
static int next_id, energy_id, feedback_id, water_id, presence_id;
static int water_sub_id = -1, presence_sub_id = -1;
static unsigned water_count, sends;
static const char energy[] = "test/energy", feedback[] = "hmi/demo/cabinet/v1/feedback";
static const char power[] = "{\"v\":1,\"pv_w\":350,\"grid_w\":-100,\"house_w\":250}";
static const char water[] =
    "{\"v\":1,\"flow_lpm\":0,\"total_m3\":15,\"today_m3\":null,\"month_m3\":null,\"year_m3\":null,"
    "\"mechroom_leak\":false,\"main_valve_leak\":false,\"main_valve_relay\":\"on\","
    "\"main_valve_position\":\"open\",\"main_valve_protection\":\"armed\",\"main_valve_gateway_ready\":true}";
static void ignore_log(const char *format, ...) { (void)format; }
#define ESP_LOGI(tag, ...) ignore_log(__VA_ARGS__)
#define ESP_LOGW(...) ((void)0)
static void comm_service_lock(void) { assert(!locked); locked = true; }
static void comm_service_unlock(void) { assert(locked); locked = false; }
#define comm_service_now_ms() now_ms
#define comm_service_manifest_apply_pending(...) false
typedef struct { uint8_t bytes[CABINET_BYTES]; } frame_t;
static frame_t last;
static bool fail_publish, fail_post;
static int client_token;
static void *s_client = &client_token;
static esp_mqtt_event_t queued;
static int pending;

#ifdef HMI_CABINET_MQTT_COMMANDS
#include "communication_settings.h"
#include "gateway_relay.h"
static comm_settings_t config = {.net={.mqtt_uri=CONFIG_HMI_GATEWAY_BROKER,
    .mqtt_user=CONFIG_HMI_PANEL_DEV_USER, .mqtt_pass="fixture"}};
static const comm_settings_t *s_settings = &config;
static int command_sub, gateway_sub, water_result_sub;
static unsigned commands;
static uint8_t packet[24];
static const char results[] = "hmi/demo/cabinet/v1/result";
static bool comm_service_running(void) { return true; }
static bool comm_service_try_valve_lock(void) { comm_service_lock(); return true; }
static void valve_dispatch(void *client) { (void)client; assert(0 && "unexpected Water command"); }
#endif

static int esp_mqtt_client_publish(void *client, const char *topic, const char *bytes, int size, int qos, int retain)
{
    assert(!locked && client == s_client);
#ifdef HMI_CABINET_MQTT_COMMANDS
    if (!strcmp(topic, "hmi/demo/cabinet/v1/command")) {
        assert(size == (int)sizeof packet && qos == 0 && !retain);
        memcpy(packet, bytes, sizeof packet);
        ++commands;
        return fail_publish ? -1 : 0;
    }
#endif
    assert(!strcmp(topic, "hmi/demo/cabinet/v1/view"));
    assert(size == CABINET_BYTES && !qos && !retain);
    if (fail_publish) return -1;
    memcpy(last.bytes, bytes, sizeof last.bytes);
    ++sends;
    return 0;
}
static int esp_mqtt_client_subscribe_single(void *client, const char *topic, int qos)
{
    assert(!locked && !qos && client == s_client);
    if (!strcmp(topic, energy)) energy_id = ++next_id;
    else if (!strcmp(topic, feedback)) feedback_id = ++next_id;
    else if (!strcmp(topic, WATER_TOPIC)) water_id = ++next_id;
    else if (!strcmp(topic, PRESENCE_TOPIC)) presence_id = ++next_id;
#ifdef HMI_CABINET_MQTT_COMMANDS
    else if (!strcmp(topic, results)) command_sub = ++next_id;
    else if (!strcmp(topic, CONFIG_HMI_GATEWAY_VALVE_BASE "/state")) gateway_sub = ++next_id;
    else if (!strcmp(topic, PANEL_LIVE_RESULT)) water_result_sub = ++next_id;
#endif
    else assert(0);
    return next_id;
}
static int esp_mqtt_dispatch_custom_event(void *client, const esp_mqtt_event_t *event)
{
    assert(client == s_client && event->client == s_client && event->event_id == MQTT_USER_EVENT);
#ifdef HMI_CABINET_MQTT_COMMANDS
    /* The GUI queues under the service lock. Only the MQTT task publishes. */
    assert(locked == (event->msg_id == 0x4342));
#else
    assert(!locked);
#endif
    if (fail_post) return -1;
    assert(!pending);
    queued = *event;
    ++pending;
    return ESP_OK;
}

#include "mqtt_events.inc"
static void emit(esp_mqtt_event_id_t id, esp_mqtt_event_t event)
{
    event.client = s_client;
    mqtt_event(NULL, NULL, id, &event);
    assert(!locked);
}
static void ack(int id, bool ok)
{
    emit(MQTT_EVENT_SUBSCRIBED, (esp_mqtt_event_t){.msg_id=id, .data_len=1, .data=ok ? "\0" : "\x80"});
}
static void fragment(const char *topic, const void *data, int total, int offset, int n, bool retained)
{
    const unsigned before = signal_reads, values = samples_read;
    emit(MQTT_EVENT_DATA, (esp_mqtt_event_t){.topic=topic, .topic_len=topic ? (int)strlen(topic) : 0,
        .data=(const char *)data + offset, .data_len=n, .total_data_len=total,
        .current_data_offset=offset, .retain=retained});
    if (!topic || !strcmp(topic, feedback)) {
        feedback_reads += signal_reads - before;
        feedback_samples += samples_read - values;
        if (offset + n == total) ++feedback_frames;
    }
}
static void message(const char *topic, const char *payload)
{
    const int n = (int)strlen(payload);
    fragment(topic, payload, n, 0, n, false);
}
static void other_topics(void)
{
    ack(presence_id, true);
    ack(water_id, true);
    ack(energy_id, true);
    assert(comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_READY);
    message(energy, power);
    message(PRESENCE_TOPIC, "{\"v\":1,\"occupied\":true}");
    message(WATER_TOPIC, water);
    gmr_water_t w = gmr_water_read(now_ms);
    assert(gmr_water_control_fresh(&w, now_ms) && gmr_water_all_dry(&w) && w.flow_lpm == 0);
    assert(gmr_presence_read(now_ms).known && gmr_presence_read(now_ms).occupied);
    comm_live_data_t snapshot;
    comm_adapter_snapshot(now_ms, &snapshot);
    assert(snapshot.source == COMM_SOURCE_ALIVE);
    assert(comm_adapter_source_alive(now_ms));
}
static void deliver(void)
{
    assert(pending == 1);
    --pending;
    emit(MQTT_USER_EVENT, queued);
}
static void tick(bool post, bool published)
{
    const unsigned before = sends;
    cabinet_view_tick();
    cabinet_view_tick();
    if (pending != (int)post)
        fprintf(stderr, "QUEUE_MISMATCH t=%llu ready=%d queued_flag=%d actual=%d expected=%d sends=%u\n",
            (unsigned long long)now_ms, (int)atomic_load(&view_ready), (int)atomic_load(&view_pending),
            pending, (int)post, sends);
    assert(pending == (int)post);
    if (post) deliver();
    assert(sends == before + (unsigned)published);
}
static void select_view(uint16_t id)
{
    gmr_cabinet_view_t v = {.flags=id ? GMR_CABINET_ACTIVE|GMR_CABINET_POPUP : 0,
        .map_id=0x789abcde, .ids={id, id}};
    assert(gmr_cabinet_publish(&v, now_ms));
}
static frame_t reply(uint16_t id, bool on)
{
    assert(last.bytes[3] == (GMR_CABINET_ACTIVE | GMR_CABINET_POPUP));
    assert((last.bytes[20] << 8 | last.bytes[21]) == id);
    uint16_t words[GMR_CABINET_WORDS] = {[8]=on ? 3 : 0, [9]=3, [10]=100, [11]=100};
    for (unsigned i=12; i<GMR_CABINET_WORDS; ++i) words[i]=UINT16_MAX;
    frame_t result;
    cabinet_pack(result.bytes, words);
    memcpy(result.bytes, last.bytes+4, 16);
    return result;
}
static void receive(const frame_t *r)
{
    fragment(feedback, r->bytes, CABINET_BYTES, 0, CABINET_BYTES, false);
}
static gmr_cabinet_output_t expect(uint16_t id, bool known, bool on)
{
    gmr_cabinet_output_t out;
    assert(gmr_cabinet_sample(now_ms, &out));
    assert(out.ids[0] == id && out.ids[1] == id);
    assert(out.valid == (known ? 3 : 0) && out.on == (on ? 3 : 0));
    if (!known) assert(out.age_ms[0] == UINT16_MAX);
    return out;
}
/* A late wake-up has no command payload. Before SUBACK it must be inert.
 * Afterwards the task must use the current selection even if the old wake-up
 * arrives while the new view is queued. A valid Energy heartbeat is separate. */
static void wifi_rejoin(void)
{
    emit(MQTT_EVENT_DISCONNECTED, (esp_mqtt_event_t){0});
    ++now_ms;
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    other_topics();
    ack(feedback_id, true);
    select_view(405);
    tick(true, true);
    const frame_t old = reply(405, true);
    receive(&old);
    const uint32_t previous = expect(405, true, true).session;
    const unsigned sent = sends;
    cabinet_view_tick();
    assert(pending == 1 && queued.msg_id == CAB_VIEW_EVENT);
    const esp_mqtt_event_t delayed = queued;
    pending = 0;
    session_lost(true, 1);
    emit(MQTT_EVENT_DISCONNECTED, (esp_mqtt_event_t){0});
    assert(!s_wifi_ready && !view_ready && !s_broker_connected);
    assert(!comm_adapter_source_alive(now_ms));
    assert(expect(405, false, false).session != previous);
    select_view(406);
    now_ms += 500;
    s_wifi_ready = true;
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    emit(MQTT_USER_EVENT, delayed);
    assert(sends == sent);
    ack(feedback_id, true);
    cabinet_view_tick();
    assert(pending == 1);
    emit(MQTT_USER_EVENT, delayed);
    deliver();
    assert(sends == sent + 1);
    const frame_t unconfirmed = reply(406, true);
    receive(&unconfirmed);
    expect(406, false, false);
    other_topics();
    receive(&old);
    expect(406, false, false);
    now_ms += 500;
    select_view(406);
    tick(true, true);
    const frame_t fresh = reply(406, false);
    receive(&fresh);
    expect(406, true, false);
    ++now_ms;
    select_view(0);
    tick(true, true);
    assert(!last.bytes[3] && !pending);
    puts("WIFI_REJOIN_PASS stale_views=0 duplicate_views=0 before_heartbeat=unknown fresh=off");
}
static void run(void)
{
    tick(false, false);
    select_view(401);
    tick(false, false);
    ack(feedback_id, true);
    assert(view_ready);
    fail_post = true;
    tick(false, false);
    fail_post = false;
    fail_publish = true;
    tick(true, false);
    fail_publish = false;
    tick(true, true);
    tick(true, false);
    frame_t first=reply(401, true);
    fragment(feedback, first.bytes, 40, 0, 40, true);
    fragment(feedback, first.bytes, 39, 0, 39, false);
    expect(401, false, false);
    fragment(feedback, first.bytes, 40, 0, 7, false);
    expect(401, false, false);
    now_ms += 65;
    fragment(NULL, first.bytes, 40, 7, 33, false);
    assert(expect(401, true, true).age_ms[0] == 165);
    now_ms += 500;
    select_view(401);
    tick(true, true);
    frame_t late=reply(401, true);
    ++now_ms;
    select_view(402);
    tick(true, true);
    frame_t current=reply(402, false);
    receive(&late);
    expect(402, false, false);
    receive(&current);
    expect(402, true, false);
    now_ms += 500;
    select_view(402);
    tick(true, true);
    frame_t old=reply(402, true);
    fragment(feedback, old.bytes, 40, 0, 15, false);
    const int prev=feedback_id;
    const uint32_t session=expect(402, true, false).session;
    cabinet_view_tick();
    assert(pending == 1);
    pending=0; /* queued event never delivered after a broken client session */
    emit(MQTT_EVENT_DISCONNECTED, (esp_mqtt_event_t){0});
    assert(!view_ready && !gmr_presence_read(now_ms).known && !gmr_water_read(now_ms).valid);
    assert(expect(402, false, false).session != session);
    tick(false, false);
    ++now_ms;
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    assert(feedback_id > prev);
    ack(prev, true);
    tick(false, false);
    other_topics();
    ack(feedback_id, true);
    fragment(NULL, old.bytes, 40, 15, 25, false);
    receive(&old);
    expect(402, false, false);
    tick(true, true);
    frame_t fresh=reply(402, true);
    receive(&fresh);
    expect(402, true, true);
    // A heartbeat remains valid exactly at its deadline. Feedback never renews it.
    now_ms += 30000;
    select_view(402);
    tick(true, true);
    frame_t boundary=reply(402, false);
    receive(&boundary);
    const uint32_t before_timeout=expect(402, true, false).session;
    ++now_ms;
    select_view(403);
    tick(true, true);
    frame_t after_timeout=reply(403, true);
    receive(&after_timeout);
    assert(expect(403, false, false).session != before_timeout);
    message(energy, power);
    receive(&after_timeout);
    expect(403, false, false);
    now_ms += 500;
    select_view(403);
    tick(true, true);
    frame_t good=reply(403, true);
    receive(&good);
    expect(403, true, true);
    ++now_ms;
    select_view(0);
    tick(true, true);
    assert(last.bytes[3] == 0);
    for (unsigned i=0; i<120; ++i) { now_ms+=500; tick(false, false); }
    emit(MQTT_EVENT_DISCONNECTED, (esp_mqtt_event_t){0});
    ++now_ms;
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    ack(feedback_id, false);
    other_topics();
    select_view(404);
    tick(false, false);
    uint16_t words[20];
    assert(gmr_cabinet_view(gmr_global(), words));
    cabinet_pack(last.bytes, words);
    frame_t denied=reply(404, true);
    receive(&denied);
    expect(404, false, false);
    assert(water_count == 3 && !view_ready);
    printf("CABINET_MQTT_PASS views=%u post_exit_ticks=120 post_exit_sends=0 water=%u presence=3\n",sends,water_count);
}
#ifdef HMI_CABINET_MQTT_COMMANDS
#include "cabinet_events.inc"
#endif
int main(void)
{
    (void)esp_mqtt_dispatch_custom_event;
    comm_mapping_t mapping = *comm_production_mapping();
    mapping.mqtt_energy_topic = energy;
    gmr_t *r = gmr_global();
    assert(comm_gmr_bootstrap_energy(r) == GMR_OK && gmr_cabinet_start(r, 17, now_ms));
    const comm_config_t cfg = {COMM_TRANSPORT_MQTT, &mapping, 30000, r};
    assert(!comm_adapter_source_alive(now_ms));
    assert(comm_adapter_start_live_mqtt(&cfg, now_ms) == COMM_OK);
    assert(!comm_adapter_source_alive(now_ms));
    comm_mqtt_session_init(&s_session, &mapping, NULL);
    configure_topics("bad/area");
    assert(!view_topic[0] && !feedback_topic[0]);
#ifdef HMI_CABINET_MQTT_COMMANDS
    assert(!cab_result_topic[0] && !cab_command_topic[0]);
#endif
    configure_topics("demo");
#ifdef HMI_CABINET_MQTT_COMMANDS
    assert(!strcmp(cab_result_topic, results));
#endif
    now_ms=1000;
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    other_topics();
    if (!feedback_id) {
        fputs("NO_CABINET_SUBSCRIPTION Energy+Water+Presence OK\n", stderr);
        return 2;
    }
    run();
    wifi_rejoin();
#ifdef HMI_CABINET_MQTT_COMMANDS
    exercise_commands();
#endif
    // The usual snapshot is a positive control for the instrumentation.
    assert(signal_reads > feedback_reads && samples_read > feedback_samples && feedback_frames >= 10);
    printf("MEASURE frames=%u signal_batches=%u signal_samples=%u controls=%u\n",
            feedback_frames, feedback_reads, feedback_samples, signal_reads-feedback_reads);
    assert(!feedback_reads && !feedback_samples);
    assert(comm_adapter_stop(now_ms));
    assert(!comm_adapter_source_alive(now_ms));
    return 0;
}
