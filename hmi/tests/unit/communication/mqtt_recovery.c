/* The broker disappears while the station keeps its IP. Drive the real MQTT
 * handlers, session, adapter, GMR and Energy chart with a monotonic test clock.
 * The SDK and network I/O are simulated. Only view messages may leave the handler. */
#include <assert.h>
#include <stdatomic.h>
#include <string.h>

#include "cabinet_wire.h"
#include "comm_link_stats.h"
#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "communication_mqtt_session.h"
#include "communication_water.h"
#include "energy_gmr.h"
#include "energy_history.h"
#include "gmr_data.h"

typedef enum {
    MQTT_EVENT_CONNECTED, MQTT_EVENT_SUBSCRIBED, MQTT_EVENT_DATA,
    MQTT_EVENT_ERROR, MQTT_EVENT_DISCONNECTED, MQTT_USER_EVENT
} esp_mqtt_event_id_t;
typedef void *esp_event_base_t;
typedef void *esp_mqtt_client_handle_t;
typedef struct {
    void *client;
    int msg_id, topic_len, data_len, current_data_offset, total_data_len;
    const char *topic, *data;
    bool retain;
    struct { int error_type, esp_transport_sock_errno; } *error_handle;
} event_t, *esp_mqtt_event_handle_t;

enum { MQTT_ERROR_TYPE_TCP_TRANSPORT = 2 };
static const char energy_topic[] = "test/energy", feedback_name[] = "test/feedback";
static uint64_t now_ms, s_next_rssi_ms;
static bool s_wifi_ready = true;
static uint32_t s_wifi_generation;
static int s_rssi = -65;
static atomic_bool s_broker_connected;
static unsigned views_sent;
static uint8_t view_packet[CABINET_BYTES];
static comm_mqtt_session_t s_session;
static comm_link_history_t s_history;
static comm_rx_stats_t s_rx;
static int next_id, energy_id, feedback_id, water_id, water_sub_id = -1;
static unsigned water_count;

static void ignore_log(const char *format, ...) { (void)format; }
#define ESP_LOGI(tag, ...) ignore_log(__VA_ARGS__)
#define ESP_LOGW(...) ((void)0)
#define comm_service_lock() ((void)0)
#define comm_service_unlock() ((void)0)
#define comm_service_now_ms() now_ms
#define comm_service_manifest_apply_pending(...) false

static int esp_mqtt_client_publish(void *client, const char *topic, const char *bytes, int size, int qos, int retain)
{
    (void)client;
    assert(!strcmp(topic, "test/view") && size == CABINET_BYTES && !qos && !retain);
    memcpy(view_packet, bytes, sizeof view_packet);
    ++views_sent;
    return 0;
}

static int esp_mqtt_client_subscribe_single(void *client, const char *topic, int qos)
{
    (void)client;
    assert(qos == 0);
    if (!strcmp(topic, energy_topic)) energy_id = ++next_id;
    else if (!strcmp(topic, feedback_name)) feedback_id = ++next_id;
    else if (!strcmp(topic, WATER_TOPIC)) water_id = ++next_id;
    else assert(0);
    return next_id;
}

#include "mqtt_events.inc"

static void emit(esp_mqtt_event_id_t id, event_t event)
{
    mqtt_event(NULL, NULL, id, &event);
}

static void connect_broker(void)
{
    const int previous = next_id;
    emit(MQTT_EVENT_CONNECTED, (event_t){0});
    assert(s_broker_connected && !view_ready);
    assert(next_id == previous + 3 && energy_id > previous && feedback_id > previous && water_id > previous);
    assert(comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_PENDING);
}

static void acknowledge(int id, bool granted)
{
    emit(MQTT_EVENT_SUBSCRIBED, (event_t){.msg_id=id, .data_len=1, .data=granted ? "\0" : "\x80"});
}

static void publish(const char *topic, const char *payload, bool retained)
{
    const int n = (int)strlen(payload);
    emit(MQTT_EVENT_DATA, (event_t){.topic=topic, .topic_len=(int)strlen(topic),
                                    .data=payload, .data_len=n, .total_data_len=n, .retain=retained});
}

static energy_history_t chart;
static void sample(gmr_t *registry, comm_source_state_t source, bool fresh)
{
    comm_live_data_t snapshot;
    comm_adapter_tick(now_ms);
    comm_adapter_snapshot(now_ms, &snapshot);
    assert(snapshot.source == source);
    energy_display_data_t d;
    energy_gmr_read(registry, now_ms, &d);
    assert(d.has_sample == fresh && energy_display_valid(d.grid) == fresh);
    if (fresh) assert(d.received_ms == now_ms);
    else assert(d.grid.state == ENERGY_DISPLAY_STALE);
    energy_history_add(&chart, now_ms, &d);
}

static const char dry[] =
    "{\"v\":1,\"flow_lpm\":2,\"total_m3\":12.5,\"today_m3\":null,\"month_m3\":null,\"year_m3\":null,"
    "\"mechroom_leak\":false,\"main_valve_leak\":false,\"main_valve_relay\":\"on\","
    "\"main_valve_position\":\"open\",\"main_valve_protection\":\"armed\",\"main_valve_gateway_ready\":true}";
static const char wet[] =
    "{\"v\":1,\"flow_lpm\":0,\"total_m3\":13,\"today_m3\":null,\"month_m3\":null,\"year_m3\":null,"
    "\"mechroom_leak\":true,\"main_valve_leak\":true,\"main_valve_relay\":\"off\"}";

static void no_water_feedback(gmr_water_t w)
{
    assert(!gmr_water_control_fresh(&w, now_ms));
    assert(w.leak == GMR_WATER_UNKNOWN && w.group_leak == GMR_WATER_UNKNOWN);
    assert(w.relay == GMR_RELAY_UNKNOWN && w.position == GMR_VALVE_UNKNOWN);
    assert(w.protection == GMR_PROTECTION_UNKNOWN && w.gateway.ready == GMR_GUARD_UNKNOWN);
}

static void water_recovers_independently(gmr_t *registry, const char *energy)
{
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    connect_broker();
    acknowledge(energy_id, true);
    acknowledge(water_id, true);
    acknowledge(feedback_id, true);
    publish(WATER_TOPIC, dry, true);
    assert(comm_rx_age(&s_rx, now_ms) == -1 && !gmr_water_display_read(now_ms).valid);
    no_water_feedback(gmr_water_read(now_ms));

    /* A new Water sample can precede Energy. It must not restore Energy. */
    now_ms += 1000;
    publish(WATER_TOPIC, wet, false);
    gmr_water_t w = gmr_water_display_read(now_ms);
    assert(gmr_water_control_fresh(&w, now_ms) && w.received_ms == now_ms);
    assert(w.leak == GMR_WATER_WET && w.group_leak == GMR_WATER_WET && w.relay == GMR_RELAY_OFF);
    assert((w.valid & GMR_WATER_FLOW) && w.flow_lpm == 0 && w.total_m3 == 13);
    sample(registry, COMM_SOURCE_LOST, false);

    /* Energy stays fresh throughout Water silence. Retained dry data cannot
     * replace a live wet reading or extend its original time window. */
    const uint64_t received = now_ms;
    for (int i = 1; i <= 13; ++i) {
        now_ms += 5000;
        publish(energy_topic, energy, false);
        publish(WATER_TOPIC, dry, true);
        sample(registry, COMM_SOURCE_ALIVE, true);
        const gmr_water_t raw = gmr_water_read(now_ms);
        assert(gmr_water_control_fresh(&raw, now_ms) == (now_ms - received < 15000));
        if (now_ms - received >= 30000) {
            assert(raw.state == GMR_WATER_STALE && !raw.valid);
            no_water_feedback(raw);
        }
        w = gmr_water_display_read(now_ms);
        if (now_ms - received < 15000) {
            assert(w.state == GMR_WATER_LIVE && w.leak == GMR_WATER_WET && w.received_ms == received);
        } else {
            no_water_feedback(w);
            if (now_ms - received <= 60000)
                assert(w.state == GMR_WATER_HELD && w.total_m3 == 13 && w.received_ms == received);
            else
                assert(w.state == GMR_WATER_STALE && !w.valid);
        }
    }
    publish(WATER_TOPIC, dry, false);
    assert(gmr_water_display_read(now_ms).leak == GMR_WATER_DRY);
    publish(WATER_TOPIC, "{}", false);
    w = gmr_water_display_read(now_ms);
    assert(w.state == GMR_WATER_INVALID && !w.valid);
    no_water_feedback(w);
    sample(registry, COMM_SOURCE_ALIVE, true);
}

static void view_event(bool expect_packet)
{
    const unsigned before = views_sent;
    emit(MQTT_USER_EVENT, (event_t){.msg_id=CAB_VIEW_EVENT});
    assert(views_sent == before + (unsigned)expect_packet);
}

/* Echo the session, revision, map and tick from the actual outbound bytes.
 * The selected output is also the first visible row. */
typedef struct { uint8_t bytes[CABINET_BYTES]; } feedback_t;

static feedback_t select_output(uint16_t id, bool on)
{
    const gmr_cabinet_view_t view = {.flags=GMR_CABINET_ACTIVE, .ids={id, id}, .map_id=42};
    assert(gmr_cabinet_publish(&view, now_ms));
    view_event(true);
    view_event(false);  /* A duplicate wake-up must not send another packet. */
    assert(view_packet[3] == GMR_CABINET_ACTIVE);
    assert((view_packet[20] << 8 | view_packet[21]) == id);
    assert((view_packet[22] << 8 | view_packet[23]) == id);
    uint16_t words[GMR_CABINET_WORDS] = {[8]=on ? 3 : 0, [9]=3, [10]=125, [11]=125};
    for (unsigned i = 12; i < GMR_CABINET_WORDS; ++i) words[i] = UINT16_MAX;
    feedback_t reply;
    cabinet_pack(reply.bytes, words);
    memcpy(reply.bytes, view_packet + 4, 16);
    return reply;
}

static void receive_feedback(const feedback_t *reply, bool retained)
{
    emit(MQTT_EVENT_DATA, (event_t){.topic=feedback_topic, .topic_len=sizeof feedback_name-1,
                                    .data=(const char *)reply->bytes, .data_len=CABINET_BYTES,
                                    .total_data_len=CABINET_BYTES, .retain=retained});
}

static void expect_output(uint16_t id, bool on, uint16_t age)
{
    gmr_cabinet_output_t out;
    assert(gmr_cabinet_sample(now_ms, &out));
    assert(out.ids[0] == id && out.ids[1] == id);
    assert(out.valid == (age == UINT16_MAX ? 0 : 3) && out.on == (on ? 3 : 0));
    assert(out.age_ms[0] == age && out.age_ms[1] == age);
}

static void cabinet_recovery(const char *energy)
{
    view_event(false);  /* Inactive dashboard. */
    feedback_t first = select_output(301, true);
    receive_feedback(&first, true);
    expect_output(301, false, UINT16_MAX);
    now_ms += 100;
    receive_feedback(&first, false);
    expect_output(301, true, 225);

    /* A delayed response has a real, unconsumed tick but belongs to a
     * previous selection. It cannot light the recycled row. */
    now_ms += 400;
    const feedback_t delayed = select_output(301, true);
    ++now_ms;
    const feedback_t current = select_output(302, false);
    receive_feedback(&delayed, false);
    expect_output(302, false, UINT16_MAX);
    receive_feedback(&current, false);
    expect_output(302, false, 125);

    now_ms += 500;
    const feedback_t old_session = select_output(302, true);
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    expect_output(302, false, UINT16_MAX);
    view_event(false);
    connect_broker();
    acknowledge(energy_id, true);
    acknowledge(water_id, true);
    view_event(false);
    acknowledge(feedback_id, true);
    const feedback_t reconnect = select_output(302, true);
    assert(memcmp(old_session.bytes, reconnect.bytes, 4));
    receive_feedback(&reconnect, false);  /* Connected, still no source heartbeat. */
    expect_output(302, false, UINT16_MAX);
    publish(energy_topic, energy, false);
    receive_feedback(&old_session, false);
    expect_output(302, false, UINT16_MAX);
    receive_feedback(&reconnect, false);
    expect_output(302, true, 125);

    const uint64_t heartbeat = now_ms;
    now_ms += GMR_CABINET_EXPIRY_MS - 126;
    receive_feedback(&reconnect, false);  /* Duplicates cannot extend the reading. */
    expect_output(302, true, GMR_CABINET_EXPIRY_MS - 1);
    ++now_ms;
    expect_output(302, false, UINT16_MAX);

    /* Fresh Cabinet replies cannot keep the telemetry source alive. */
    now_ms = heartbeat + 29000;
    const feedback_t near_timeout = select_output(302, true);
    receive_feedback(&near_timeout, false);
    expect_output(302, true, 125);
    now_ms = heartbeat + 30001;
    comm_adapter_tick(now_ms);
    assert(s_broker_connected && view_ready);
    expect_output(302, false, UINT16_MAX);
    const feedback_t silent = select_output(302, true);
    receive_feedback(&silent, false);
    expect_output(302, false, UINT16_MAX);

    publish(energy_topic, energy, false);
    gmr_cabinet_display(false, now_ms);
    view_event(true);
    assert(!view_packet[3] && !gmr_cabinet_active());
    view_event(false);
    receive_feedback(&silent, false);
    expect_output(0, false, UINT16_MAX);
    gmr_cabinet_display(true, now_ms);
    view_event(false);

    /* A denied optional subscription must silence outgoing view updates
     * and incoming feedback, even with live Energy and an active view. */
    const feedback_t awake = select_output(302, true);
    receive_feedback(&awake, false);
    expect_output(302, true, 125);
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    connect_broker();
    acknowledge(feedback_id, false);
    acknowledge(water_id, true);
    acknowledge(energy_id, true);
    publish(energy_topic, energy, false);
    sample(gmr_global(), COMM_SOURCE_ALIVE, true);
    assert(!view_ready && gmr_cabinet_active());
    view_event(false);
    uint16_t words[GMR_CABINET_WORDS];
    assert(gmr_cabinet_view(gmr_global(), words));
    feedback_t denied = awake;
    uint8_t bytes[CABINET_BYTES];
    cabinet_pack(bytes, words);
    memcpy(denied.bytes, bytes + 4, 16);
    receive_feedback(&denied, false);
    expect_output(302, false, UINT16_MAX);
}

void run_mqtt_recovery(void)
{
    comm_mapping_t mapping = *comm_production_mapping();
    mapping.mqtt_energy_topic = energy_topic;
    gmr_t *registry = gmr_global();
    assert(registry && comm_gmr_bootstrap_energy(registry) == GMR_OK);
    assert(gmr_cabinet_start(registry, 23, now_ms));
    strcpy(view_topic, "test/view");
    strcpy(feedback_topic, feedback_name);
    const comm_config_t config = {COMM_TRANSPORT_MQTT, &mapping, 30000, registry};
    assert(comm_adapter_start_live_mqtt(&config, now_ms) == COMM_OK);
    comm_mqtt_session_init(&s_session, &mapping, NULL);
    connect_broker();
    acknowledge(feedback_id, true);
    acknowledge(water_id, true);
    assert(comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_PENDING);
    acknowledge(energy_id, true);
    assert(view_ready && comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_READY);
    const int first_id = energy_id;
    const int first_feedback_id = feedback_id;
    now_ms = 1000;
    const char initial[] = "{\"v\":1,\"pv_w\":500,\"grid_w\":-100,\"house_w\":400}";
    publish(energy_topic, initial, false);
    sample(registry, COMM_SOURCE_ALIVE, true);
    publish(WATER_TOPIC, dry, false);
    const gmr_water_t live = gmr_water_read(now_ms);
    assert(gmr_water_control_fresh(&live, now_ms) && gmr_water_all_dry(&live));
    assert(live.relay == GMR_RELAY_ON && live.position == GMR_VALVE_OPEN);
    assert(live.protection == GMR_PROTECTION_ARMED && live.gateway.ready == GMR_GUARD_YES);

    /* A partial update and duplicate disconnect must not survive the outage. */
    emit(MQTT_EVENT_DATA, (event_t){.topic=energy_topic, .topic_len=sizeof energy_topic-1,
                                    .data=initial, .data_len=1, .total_data_len=sizeof initial-1});
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    assert(!s_broker_connected && !view_ready && comm_rx_age(&s_rx, now_ms) == -1);
    assert(s_session.stats.aborted == 1 && s_history.mqtt_losses == 1 && !s_history.link_first);
    const gmr_water_t revoked = gmr_water_read(now_ms);
    assert(revoked.state == GMR_WATER_INVALID && !revoked.valid);
    no_water_feedback(revoked);
    const gmr_water_t held = gmr_water_display_read(now_ms);
    assert(held.state == GMR_WATER_HELD && held.total_m3 == live.total_m3);
    no_water_feedback(held);
    const uint64_t six_hours = 6 * 3600000;
    for (now_ms = 2000; now_ms < six_hours; now_ms += 1000)
        sample(registry, COMM_SOURCE_LOST, false);
    assert(gmr_water_display_read(now_ms).state == GMR_WATER_STALE && !gmr_water_display_read(now_ms).valid);

    /* Failure in one session must not poison the next session. */
    connect_broker();
    acknowledge(energy_id, false);
    assert(comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_FAILED);
    emit(MQTT_EVENT_DISCONNECTED, (event_t){0});
    connect_broker();
    acknowledge(first_id, true);
    acknowledge(first_feedback_id, true);
    assert(!view_ready && comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_PENDING);
    acknowledge(feedback_id, true);
    assert(view_ready && comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_PENDING);
    acknowledge(water_id, false);  /* Optional refusal cannot block the Energy subscription. */
    acknowledge(energy_id, true);
    assert(comm_mqtt_session_sub_state(&s_session) == COMM_MQTT_SUB_READY);
    emit(MQTT_EVENT_DATA, (event_t){.data=initial+1, .data_len=sizeof initial-2,
                                    .current_data_offset=1, .total_data_len=sizeof initial-1});
    publish(energy_topic, initial, true);
    assert(comm_rx_age(&s_rx, now_ms) == -1);
    sample(registry, COMM_SOURCE_LOST, false);

    now_ms += 1000;
    publish(energy_topic, "{\"v\":1,\"pv_w\":300,\"grid_w\":0,\"house_w\":300}", false);
    assert(comm_rx_age(&s_rx, now_ms) == 0);
    sample(registry, COMM_SOURCE_ALIVE, true);
    assert(s_wifi_ready && !s_history.ip_losses && !s_wifi_generation && s_history.mqtt_losses == 2);
    energy_display_hour_t points[ENERGY_CHART_POINTS];
    assert(energy_history_view(&chart, ENERGY_SPAN_24H, points) == ENERGY_CHART_POINTS);
    const size_t last = ENERGY_CHART_POINTS - 1;
    const size_t before = last - ENERGY_CHART_POINTS / 4;
    assert(energy_display_valid(points[before].grid) && points[before].grid.watts == -100);
    for (size_t i = before + 1; i < last; i++) {
        assert(points[i].grid.state == ENERGY_DISPLAY_MISSING && isnan(points[i].grid.watts));
        assert(points[i].pv.state == ENERGY_DISPLAY_MISSING && points[i].house.state == ENERGY_DISPLAY_MISSING);
    }
    assert(energy_display_valid(points[last].grid) && points[last].grid.watts == 0);
    assert(points[last].house.watts == 300 && points[last].pv.watts == 300);

    /* A silent publisher expires independently of the connection. A later
     * update restores freshness without another round of subscriptions. */
    now_ms += config.heartbeat_timeout_ms + 1;
    publish(energy_topic, initial, true);
    sample(registry, COMM_SOURCE_LOST, false);
    assert(s_broker_connected && view_ready && comm_rx_age(&s_rx, now_ms) == 30001);
    now_ms += 1000;
    publish(energy_topic, initial, false);
    sample(registry, COMM_SOURCE_ALIVE, true);
    assert(next_id == 9 && s_session.stats.sessions == 3 && s_session.stats.subscribe_failed == 1);
    assert(!gmr_water_display_read(now_ms).valid);
    water_recovers_independently(registry, initial);
    assert(next_id == 12 && water_count == 3 && s_wifi_ready && !s_history.ip_losses);
    cabinet_recovery(initial);
    assert(comm_adapter_stop(now_ms));
}
