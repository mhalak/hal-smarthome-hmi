/* Wi-Fi + MQTT transport driver for the CommunicationAdapter (#50).
 *
 * This file is glue: it forwards client events to comm_mqtt_session (subscription plan,
 * session generations, fragment reassembly, all host tested) and the results to the
 * adapter. Outbound action requests require a separate opt-in build profile.
 * Wi-Fi credentials are kept in RAM only (WIFI_STORAGE_RAM) and are never
 * logged. No automatic failover: this driver exists only when the MQTT transport is the
 * configured one, and the UART is never touched. */
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif

#include "communication_adapter_c.h"
#include "comm_service_internal.h"
#include "comm_link_stats.h"
#include "gmr_data.h"
#include "../src/cabinet_wire.h"
#include "comm_service.h"
#include "comm_actions.h"
#include "../src/communication_water.h"
#include "../src/communication_presence.h"
#if HMI_PRESENCE_LIVE
static int presence_sub_id = -1;
#endif

static const char *TAG = "comm_mqtt";
#if HMI_WATER_LIVE
static int water_sub_id=-1;
static unsigned water_count;
#endif

static const comm_settings_t *s_settings;
static comm_mqtt_session_t s_session;           /* guarded by comm_service_lock() */
static esp_mqtt_client_handle_t s_client;
static uint32_t s_wifi_attempt;
static char s_client_id[COMM_CLIENT_ID_MAX + 1];
static esp_netif_t *s_netif;
static bool s_wifi_inited, s_handlers, s_retry_registered;
static bool s_wifi_ready; /* guarded by comm_service_lock() */
static uint32_t s_wifi_generation;
static int32_t s_rssi;
static comm_rx_stats_t s_rx = {.peak_ms = -1};
static comm_link_history_t s_history;
static uint64_t s_next_rssi_ms;
static atomic_bool s_broker_connected;
static atomic_bool radio_busy; /* Manual scan or a station restart, never both. */
static atomic_uint radio_restarts;
static atomic_uint radio_try_s; /* Boot seconds of last stop attempt, including failures. */

/* The timer can only queue a wake-up. The MQTT task re-reads the current
 * view and owns the packet, topics and last successfully published view. */
enum { CAB_VIEW_EVENT=0x4356 };
static char view_topic[COMM_TOPIC_MAX],feedback_topic[COMM_TOPIC_MAX];
static int view_sub=-1;
static atomic_bool view_ready,view_pending,view_sent;
static uint16_t last_view[GMR_CABINET_WORDS];

static void publish_view(esp_mqtt_client_handle_t client)
{
    uint16_t words[GMR_CABINET_WORDS];
    uint8_t bytes[CABINET_BYTES];
    if(!atomic_load(&view_ready) || !atomic_load(&s_broker_connected) ||
       !gmr_cabinet_view(gmr_global(),words))return;
    const bool active=(words[1]&GMR_CABINET_ACTIVE)!=0;
    if((!active && !atomic_load(&view_sent)) || !memcmp(last_view,words,sizeof words))return;
    cabinet_pack(bytes,words);
    if(esp_mqtt_client_publish(client,view_topic,(const char *)bytes,sizeof bytes,0,0)>=0){
        memcpy(last_view,words,sizeof words);
        atomic_store(&view_sent,active);
    }
}

#ifdef CONFIG_HMI_GATEWAY_VALVE
#include "esp_random.h"
#include "../src/gateway_relay.h"
#include <sys/time.h>
#if !CONFIG_HMI_MAIN_VALVE_CONTROL
#error Missing gateway UI binding
#endif

/* A custom event cannot wake a read poll already in progress. Budget
 * well below the 250 ms interval between virtual button samples. */
_Static_assert(CONFIG_MQTT_POLL_READ_TIMEOUT_MS>0 && CONFIG_MQTT_POLL_READ_TIMEOUT_MS<=100,
               "Set the gateway MQTT read poll to 50 ms");
_Static_assert(CONFIG_MQTT_EVENT_QUEUE_SIZE>=4,"Reserve space for hold, complete and release");
#define GATEWAY_STATE CONFIG_HMI_GATEWAY_VALVE_BASE "/state"
#define GATEWAY_SET CONFIG_HMI_GATEWAY_VALVE_BASE "/set"
_Static_assert(sizeof(CONFIG_HMI_GATEWAY_VALVE_BASE)>2 && sizeof(CONFIG_HMI_GATEWAY_BROKER)>8,
               "Missing private gateway binding");
_Static_assert(sizeof(GATEWAY_STATE)<=COMM_TOPIC_MAX, "Valve topic too long");
static gateway_relay_t valve;
static int valve_sub=-1;
static char valve_id[33];
static int result_sub=-1;
#ifdef CONFIG_HMI_HA_REGENERATION
#include "comm_ha_action.inc"
#endif
static bool valve_ready(void)
{
    return s_wifi_ready && atomic_load(&s_broker_connected) && valve.subscribed;
}

#ifdef HMI_CABINET_MQTT_COMMANDS
_Static_assert(COMM_CLIENT_ID_MAX+sizeof("hmi//cabinet/v1/command")<=COMM_TOPIC_MAX,
               "Cabinet command topic too long");
#include "comm_cabinet_v1.inc"
#elif defined(HMI_CABINET_ROUTES_FILE)
#include "comm_cabinet.inc"
#endif

static void valve_status(comm_action_result_t *out)
{
    gateway_expire(&valve,comm_service_now_ms());
    const gmr_water_t w=gmr_water_read(comm_service_now_ms());
    const bool panel=w.protection==GMR_PROTECTION_ARMED &&
                      w.gateway.hmi_open_permitted==GMR_GUARD_YES;
    out->ready=valve_ready() && (!panel || (valve.result_ready && valve.known && !valve.on));
    out->state=gateway_completion_queued(&valve)?COMM_ACTION_QUEUED:valve.state;
    if(valve.request_only){
        /* Manual requests use both Water and relay telemetry. Do not offer
         * a new gesture when the two sources disagree after reconnect.
         * During an outstanding request the two reports may arrive apart. */
        const bool waiting=out->state==COMM_ACTION_QUEUED || out->state==COMM_ACTION_SENT ||
                           out->state==COMM_ACTION_ACCEPTED;
        const bool aligned=valve.known && w.relay==(valve.on?GMR_RELAY_ON:GMR_RELAY_OFF);
        out->ready=out->ready && valve.result_ready &&
                   (w.protection!=GMR_PROTECTION_DISARMED || waiting || aligned);
    }
    memcpy(out->request_id,valve_id,sizeof valve_id);
}

bool comm_service_action_status(comm_action_result_t *out)
{
    if(!out || !comm_service_running())return false;
    if(!comm_service_try_valve_lock()){
        ESP_LOGW(TAG,"HMI_HOLD poll=lock_timeout");
        return false;
    }
    valve_status(out);
    comm_service_unlock();
    return true;
}

static bool valve_submit(comm_action_t kind,unsigned slot,uint32_t session,comm_action_result_t *out)
{
    if(!out || slot || (kind<COMM_MAIN_VALVE_ON || kind>COMM_MAIN_VALVE_OPEN_PRESS) ||
       !comm_service_running())return false;
    if(!comm_service_try_valve_lock()){
        ESP_LOGW(TAG,"HMI_HOLD submit=lock_timeout phase=%u",(unsigned)kind);
        return false;
    }
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    const bool ready=valve_ready();
    bool ok=ready && (!session || session==w.manual_session) && gateway_queue(&valve,&w,kind,now);
    const char *fault=!ready?"transport_not_ready":
                      kind!=COMM_MAIN_VALVE_OPEN_PRESS && valve.hold_fault?valve.hold_fault:
                      !gmr_water_control_fresh(&w,now)?"water_stale":
                      !valve.result_ready?"result_unavailable":
                      !valve.known || valve.on?"relay_changed":
                      !gmr_water_live_request(&w)?"guard_changed":"queue_rejected";
    if(ok){
        esp_mqtt_event_t event={.client=s_client,.event_id=MQTT_USER_EVENT};
        if(esp_mqtt_dispatch_custom_event(s_client,&event)!=ESP_OK){
            fault="event_queue_failed";
            gateway_button_cancel(&valve);
            valve.state=COMM_ACTION_REJECTED;
            ok=false;
        }else if(kind==COMM_MAIN_VALVE_OPEN_PRESS || kind==COMM_MAIN_VALVE_OFF || kind==COMM_MAIN_VALVE_ON){
            uint8_t bytes[16];
            esp_fill_random(bytes,sizeof bytes);
            for(unsigned i=0;i<16;i++)snprintf(valve_id+2*i,3,"%02x",(unsigned)bytes[i]);
        }
        if(ok)valve_status(out);
    }
    comm_service_unlock();
    if(!ok && kind>=COMM_MAIN_VALVE_DISARM)
        ESP_LOGW(TAG,"HMI_VALVE button=rejected phase=%u reason=%s",(unsigned)kind,fault);
    return ok;
}

bool comm_service_action_submit(comm_action_t kind,unsigned slot,comm_action_result_t *out)
{
    return valve_submit(kind,slot,0,out);
}

#ifdef HMI_CABINET_CONTROL
bool comm_service_cabinet_manual(comm_action_t action,uint32_t session,comm_action_result_t *out)
{
    if(!session || (action!=COMM_MAIN_VALVE_ON && action!=COMM_MAIN_VALVE_OFF))return false;
    return valve_submit(action,0,session,out);
}
#endif

static void valve_dispatch(esp_mqtt_client_handle_t client)
{
    comm_service_lock();
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    char frame[192];
    struct timeval tv={0};
    gettimeofday(&tv,NULL);
    const uint64_t utc_ms=(uint64_t)tv.tv_sec*1000+tv.tv_usec/1000;
    const bool ready=client==s_client && valve_ready();
    const comm_action_t phase=valve.button;
    const bool had_sample=phase || valve.release_pending;
    const uint64_t elapsed=had_sample?(phase?valve.button_time:now)-valve.started:0;
    const uint64_t queued_ms=phase?now-valve.button_time:0;
    const bool manual=valve.request_only && valve.state==COMM_ACTION_QUEUED;
    const bool button=ready && gateway_button_take(&valve,&w,now,valve_id,utc_ms,frame,sizeof frame);
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
    const char *topic=PANEL_LIVE_REQUEST;
    const char *payload=button?frame:NULL;
#else
    const char *topic=button?PANEL_LIVE_REQUEST:GATEWAY_SET;
    const char *payload=button?frame:ready?gateway_take(&valve,&w,now):NULL;
#endif
    char release_frame[192];
    const bool paired=manual && button &&
        gateway_manual_frame(valve.command,true,valve_id,utc_ms,release_frame,sizeof release_frame);
    const char *fault=valve.hold_fault;
    comm_service_unlock();
    if(!payload){
        if(had_sample)ESP_LOGW(TAG,"HMI_HOLD dispatch_block=%s ms=%llu queue_ms=%llu",
                              !ready?"transport_not_ready":fault?fault:"no_sample",
                              (unsigned long long)elapsed,(unsigned long long)queued_ms);
        return;
    }
    int rc=esp_mqtt_client_publish(client,topic,payload,strlen(payload),0,0);
    if(manual && rc>=0)
        rc=paired?esp_mqtt_client_publish(client,topic,release_frame,strlen(release_frame),0,0):-1;
    if(rc<0){
        comm_service_lock();
        if(button)gateway_button_cancel(&valve);
        if(valve.state==COMM_ACTION_SENT)valve.state=COMM_ACTION_UNKNOWN;
        comm_service_unlock();
    }
    if(!button || rc<0)ESP_LOGI(TAG,"HMI_VALVE publish=%s",rc<0?"failed":"sent");
    if(manual)ESP_LOGI(TAG,"HMI_VALVE manual_publish=%s",rc<0?"failed":"sent");
    else if(button)
        ESP_LOGI(TAG,"HMI_VALVE button=%s ms=%llu queue_ms=%llu dispatch_ms=%llu ok=%d",
                 phase==COMM_MAIN_VALVE_OPEN_PRESS?"press":phase==COMM_MAIN_VALVE_HOLD?"hold":
                 phase==COMM_MAIN_VALVE_DISARM?"complete":"release",(unsigned long long)elapsed,
                 (unsigned long long)queued_ms,(unsigned long long)(comm_service_now_ms()-now),(int)(rc>=0));
}
#endif

#ifndef CONFIG_HMI_GATEWAY_VALVE
bool comm_service_action_submit(comm_action_t kind, unsigned slot, comm_action_result_t *out)
{
    (void)kind; (void)slot; (void)out;
    return false;
}
bool comm_service_action_status(comm_action_result_t *out)
{
    (void)out;
    return false;
}
#endif

bool comm_service_mqtt_broker_connected(void) { return atomic_load(&s_broker_connected); }

void comm_mqtt_driver_stats(comm_mqtt_session_stats_t *out) { *out = s_session.stats; }
bool comm_mqtt_driver_wifi_ready(void) { return s_wifi_ready; }

void comm_mqtt_driver_link_stats(comm_diagnostics_t *out)
{
    out->wifi_loss_ms=s_history.wifi_loss_ms;
    out->mqtt_loss_ms=s_history.mqtt_loss_ms;
    out->wifi_reason=s_history.loss_reason;
    out->join_reason=s_wifi_ready?0:s_history.join_reason;
    out->wifi_channel=s_wifi_ready?s_history.channel:0;
    out->wifi_rssi=s_wifi_ready?s_rssi:0;
    out->radio_restarts=atomic_load(&radio_restarts);
}

/* Never hold the adapter lock across a Wi-Fi driver call. A disconnect
 * while sampling invalidates the response even if we already reconnected. */
int32_t comm_mqtt_driver_rssi(void)
{
    comm_service_lock();
    const uint64_t now = comm_service_now_ms();
    if (now < s_next_rssi_ms) {
        const int32_t cached = s_rssi;
        comm_service_unlock();
        return cached;
    }
    const bool ready = s_wifi_ready;
    const uint32_t generation = s_wifi_generation;
    s_next_rssi_ms = now + 5000;
    comm_service_unlock();

    int dbm = 0;
    uint8_t primary = 0;
    wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
    wifi_bandwidth_t bandwidth;
    unsigned width = 0;
    if (ready) {
        if (esp_wifi_sta_get_rssi(&dbm) != ESP_OK || dbm >= 0 || dbm <= -128) dbm = 0;
        if (esp_wifi_get_channel(&primary, &secondary) != ESP_OK) {
            primary = 0;
            secondary = WIFI_SECOND_CHAN_NONE;
        }
        if (esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth) == ESP_OK)
            width = bandwidth == WIFI_BW_HT20 ? 20 : bandwidth == WIFI_BW_HT40 ? 40 : 0;
    }

    comm_service_lock();
    if (generation != s_wifi_generation) {
        comm_service_unlock();
        return 0;
    }
    s_rssi = dbm;
    s_history.channel=primary;
    const bool broker = atomic_load(&s_broker_connected);
    const uint32_t session = s_session.stats.sessions;
    const int32_t age = comm_rx_age(&s_rx, comm_service_now_ms());
    const int32_t peak = comm_rx_take_peak(&s_rx);
    const comm_link_history_t history = s_history;
    comm_service_unlock();

    /* No SSID, addresses, topics or payloads. Zero radio values mean unknown,
     * except sec=0 on HT20. Missing receive intervals are reported as -1. */
    ESP_LOGI(TAG, "HMI_NET wifi=%d mqtt=%d sess=%lu rssi=%d ch=%u sec=%d bw=%u "
                  "rx_age_ms=%ld gap_max_ms=%ld ip_losses=%lu mqtt_losses=%lu "
                  "last_loss_s=%lu link_first=%d last_rssi=%d reason=%d sock_errno=%d "
                  "wifi_loss_s=%lu loss_reason=%d join_reason=%d radio_restarts=%u radio_try_s=%u",
             (int)ready, (int)broker, (unsigned long)session, dbm, (unsigned)primary,
             secondary == WIFI_SECOND_CHAN_ABOVE ? 1 : secondary == WIFI_SECOND_CHAN_BELOW ? -1 : 0,
             width, (long)age, (long)peak, (unsigned long)history.ip_losses,
             (unsigned long)history.mqtt_losses, (unsigned long)history.last_s,
             (int)history.link_first, history.rssi, history.wifi_reason, history.socket_errno,
             (unsigned long)(history.wifi_loss_ms/1000), history.loss_reason,
             ready ? 0 : history.join_reason, atomic_load(&radio_restarts), atomic_load(&radio_try_s));
    return dbm;
}

/* The network or broker connection is gone: the session ends and the adapter is told. */
static void session_lost(bool wifi_lost, int reason)
{
    comm_service_lock();
    comm_link_end(&s_history, wifi_lost && s_wifi_ready, atomic_load(&s_broker_connected),
                  comm_service_now_ms(), s_rssi, reason);
    atomic_store(&s_broker_connected, false);
    atomic_store(&view_ready,false);
    comm_rx_reset(&s_rx);
    if (wifi_lost) {
        s_wifi_ready = false;
        ++s_wifi_generation;
        s_rssi = 0;
        s_next_rssi_ms = 0;
    }
    comm_mqtt_session_end(&s_session);
#if HMI_PRESENCE_LIVE
    gmr_presence_invalidate();
#endif
#ifdef CONFIG_HMI_GATEWAY_VALVE
    const bool interrupted=valve.holding || valve.button || valve.release_pending;
    gateway_disconnect(&valve);
#ifdef CONFIG_HMI_HA_REGENERATION
    ha_disconnect();
#endif
#ifdef HMI_CABINET_CONTROL
    cab_disconnect();
#endif
    valve_sub=result_sub=-1;
#endif
#if HMI_WATER_LIVE
    gmr_water_disconnect();
#endif
    comm_adapter_on_mqtt_connection(comm_service_now_ms(), false);
    comm_service_unlock();
#ifdef CONFIG_HMI_GATEWAY_VALVE
    if(interrupted)ESP_LOGW(TAG,"HMI_HOLD disconnected=%s",wifi_lost?"wifi":"mqtt");
#endif
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
    if(id==MQTT_USER_EVENT && ev->msg_id==CAB_VIEW_EVENT){
        publish_view(ev->client);
        atomic_store(&view_pending,false);
        return;
    }
    switch ((esp_mqtt_event_id_t)id) {
#ifdef CONFIG_HMI_GATEWAY_VALVE
    case MQTT_USER_EVENT:
#ifdef CONFIG_HMI_HA_REGENERATION
        if(ev->msg_id>=HA_ACTION_EVENT && ev->msg_id<=HA_ACTION_EVENT+4){
            ha_dispatch(ev->client,(unsigned)(ev->msg_id-HA_ACTION_EVENT));
            break;
        }
#endif
#ifdef HMI_CABINET_CONTROL
        if(ev->msg_id==CAB_EVENT){cab_dispatch(ev->client);break;}
#endif
        valve_dispatch(ev->client);
        break;
#endif
    case MQTT_EVENT_CONNECTED: {
        comm_service_lock();
#ifdef CONFIG_HMI_GATEWAY_VALVE
        gateway_disconnect(&valve);
#ifdef CONFIG_HMI_HA_REGENERATION
        ha_disconnect();
#endif
#ifdef HMI_CABINET_CONTROL
        cab_disconnect();
#endif
        valve_sub=result_sub=-1;
#endif
        s_history.pending_errno = 0;
        /* A view wake-up can be lost with the previous session. A late one
         * only re-reads the current view, gated by the new feedback SUBACK. */
        atomic_store(&view_ready,false);
        atomic_store(&view_pending,false);
        atomic_store(&view_sent,false);
        atomic_store(&s_broker_connected, s_wifi_ready);
        comm_rx_reset(&s_rx);
        comm_mqtt_session_begin(&s_session);
        const int n = comm_mqtt_session_topic_count(&s_session);
        comm_service_unlock();
        memset(last_view,0,sizeof last_view);
        view_sub=-1;
        if(feedback_topic[0] && gmr_cabinet_bound(gmr_global()))
            view_sub=esp_mqtt_client_subscribe_single(ev->client,feedback_topic,0);
        for (int i = 0; i < n; i++) {
            /* QoS 0: telemetry is replaced by the next value, and the heartbeat decides freshness. */
            const int msg_id = esp_mqtt_client_subscribe_single(ev->client, comm_mqtt_session_topic(&s_session, i), 0);
            comm_service_lock();
            comm_mqtt_session_subscribe_sent(&s_session, i, msg_id);
            comm_service_unlock();
        }
#if HMI_PRESENCE_LIVE
        gmr_presence_invalidate();
        if (HMI_DISPLAY_AREA[0]) {
            presence_sub_id = esp_mqtt_client_subscribe_single(ev->client, PRESENCE_TOPIC, 0);
            if (presence_sub_id < 0) ESP_LOGW(TAG, "HMI_PRESENCE subscription=failed");
        }
#endif
#if HMI_WATER_LIVE
#ifdef CONFIG_HMI_GATEWAY_VALVE
        const comm_network_t *net=&s_settings->net;
        if(!strpbrk(GATEWAY_SET,"+# ") &&
           (!strcmp(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER) ||
            (!strncmp(net->mqtt_uri,"mqtt://",7) && !strcmp(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER ":1883")) ||
            (!strncmp(net->mqtt_uri,"mqtts://",8) && !strcmp(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER ":8883"))) &&
           net->mqtt_user[0] && net->mqtt_pass[0] && !s_settings->named_prefix[0]){
            const int sub=esp_mqtt_client_subscribe_single(ev->client,GATEWAY_STATE,0);
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
            const bool panel=gateway_dev_panel(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER,
                                               net->mqtt_user,CONFIG_HMI_PANEL_DEV_USER);
#else
            const bool panel=gateway_panel_identity(net->mqtt_uri,net->mqtt_user,CONFIG_HMI_PANEL_MQTT_USER);
#endif
            const int result=panel?esp_mqtt_client_subscribe_single(ev->client,PANEL_LIVE_RESULT,0):-1;
#ifdef CONFIG_HMI_HA_REGENERATION
            const int action_sub=panel && ha.result_topic[0]?
                esp_mqtt_client_subscribe_single(ev->client,ha.result_topic,0):-1;
#endif
#ifdef HMI_CABINET_MQTT_COMMANDS
            const int cab_sub=panel && cab_result_topic[0] && view_sub>0?
                esp_mqtt_client_subscribe_single(ev->client,cab_result_topic,0):-1;
#endif
            comm_service_lock();
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
            valve.request_only=true;
#endif
#ifdef HMI_CABINET_MQTT_COMMANDS
            cab_result_sub=cab_sub;
#endif
#ifdef HMI_CABINET_CONTROL
            cab_authorized=panel;
#endif
            result_sub=result;
#ifdef CONFIG_HMI_HA_REGENERATION
            ha_sub=action_sub;
#endif
            valve_sub=sub;
            comm_service_unlock();
            ESP_LOGI(TAG,"HMI_VALVE binding=%s",sub>=0?"matched":"failed");
        }else ESP_LOGW(TAG,"HMI_VALVE binding=unmatched");
#endif
        /* An optional subscription. Water denial must not disable Energy. */
        water_sub_id=esp_mqtt_client_subscribe_single(ev->client,WATER_TOPIC,0);
        if(water_sub_id<0)ESP_LOGW(TAG,"HMI_WATER subscription=failed");
#endif
        break;
    }
    case MQTT_EVENT_SUBSCRIBED: {
        /* Return code 0x80 is a refusal. If this client version does not deliver the return
         * codes, a refusal goes unnoticed here and shows as a silent topic: stale, never wrong. */
        const bool granted = !(ev->data_len > 0 && ev->data && (uint8_t)ev->data[0] == 0x80);
        if(view_sub>=0 && ev->msg_id==view_sub){
            view_sub=-1;
            const bool ok=ev->data_len==1 && ev->data && ev->data[0]==0;
            atomic_store(&view_ready,ok);
            ESP_LOGI(TAG,"HMI_CABINET view subscription=%s",ok?"granted":"refused");
            break;
        }
        comm_service_lock();
#if HMI_PRESENCE_LIVE
        if (presence_sub_id >= 0 && ev->msg_id == presence_sub_id) {
            presence_sub_id = -1;
            comm_service_unlock();
            ESP_LOGI(TAG, "HMI_PRESENCE subscription=%s", granted ? "granted" : "refused");
            break;
        }
#endif
#if HMI_WATER_LIVE
#ifdef CONFIG_HMI_GATEWAY_VALVE
#ifdef HMI_CABINET_CONTROL
        if(cab_ack(ev->msg_id,ev->data_len==1 && ev->data && ev->data[0]==0)){
            comm_service_unlock();
            break;
        }
#endif
#ifdef CONFIG_HMI_HA_REGENERATION
        if(ha_sub>0 && ev->msg_id==ha_sub){
            ha_sub=-1;
            ha.subscribed=ev->data_len==1 && ev->data && ev->data[0]==0;
            for(unsigned i=0;i<4;i++)service_actions[i].subscribed=ha.subscribed;
            comm_service_unlock();
            break;
        }
#endif
        if(result_sub>=0 && ev->msg_id==result_sub){
            result_sub=-1;
            valve.result_ready=ev->data_len==1 && ev->data && ev->data[0]==0;
            ESP_LOGI(TAG,"HMI_VALVE result_subscription=%s",valve.result_ready?"granted":"denied");
            comm_service_unlock();
            break;
        }
        if(valve_sub>=0 && ev->msg_id==valve_sub){
            valve_sub=-1;
            valve.subscribed=ev->data_len==1 && ev->data && ev->data[0]==0;
            ESP_LOGI(TAG,"HMI_VALVE subscription=%s",valve.subscribed?"granted":"denied");
            comm_service_unlock();
            break;
        }
#endif
        if(water_sub_id>=0 && ev->msg_id==water_sub_id){
            water_sub_id=-1;
            comm_service_unlock();
            ESP_LOGI(TAG,"HMI_WATER subscription=%s",granted?"granted":"refused");
            break;
        }
#endif
        const comm_mqtt_sub_state_t st = comm_mqtt_session_on_suback(&s_session, ev->msg_id, granted);
        if (st == COMM_MQTT_SUB_READY) comm_adapter_on_mqtt_connection(comm_service_now_ms(), true);
        comm_service_unlock();
        if (st == COMM_MQTT_SUB_FAILED) ESP_LOGW(TAG, "a subscription was refused; session not used");
        break;
    }
    case MQTT_EVENT_DATA: {
        comm_mqtt_reply_t reply;
        bool have_reply = false;
        uint32_t reply_generation = 0;
        comm_service_lock();
        comm_mqtt_message_t msg;
        if (comm_mqtt_session_fragment(&s_session, ev->topic, (size_t)ev->topic_len, (const uint8_t *)ev->data,
                                       (size_t)ev->data_len, (size_t)ev->current_data_offset,
                                       (size_t)ev->total_data_len, ev->retain, &msg) == COMM_MQTT_FRAG_MESSAGE) {
            if(feedback_topic[0] && !strcmp(msg.topic,feedback_topic)){
                if(atomic_load(&s_broker_connected) && atomic_load(&view_ready)){
                    const uint64_t now=comm_service_now_ms();
                    const bool alive=comm_adapter_source_alive(now);
                    (void)cabinet_receive(gmr_global(),msg.payload,msg.length,msg.retained,alive,now);
                }
                comm_service_unlock();
                break;
            }
            if (atomic_load(&s_broker_connected))
                comm_rx_note(&s_rx, comm_service_now_ms(), msg.retained);
#if HMI_WATER_LIVE
#ifdef CONFIG_HMI_GATEWAY_VALVE
#ifdef HMI_CABINET_CONTROL
            if(cab_feedback(msg.topic,msg.payload,msg.length,msg.retained)){
                comm_service_unlock();
                break;
            }
#endif
#ifdef CONFIG_HMI_HA_REGENERATION
            if(!strcmp(msg.topic,ha.result_topic)){
                ha_receive((const char *)msg.payload,msg.length,msg.retained,comm_service_now_ms());
                comm_service_unlock();
                break;
            }
#endif
            if(!strcmp(msg.topic,PANEL_LIVE_RESULT)){
                const bool had_receipt=valve.receipt;
                const comm_action_state_t previous_state=valve.state;
                gateway_receipt(&valve,valve_id,msg.payload,msg.length,msg.retained,comm_service_now_ms());
                const char *outcome=!had_receipt && valve.receipt?"confirmed":
                    previous_state!=valve.state && valve.state==COMM_ACTION_REJECTED?"failed":"ignored";
                comm_service_unlock();
                ESP_LOGI(TAG,"HMI_HOLD controller=%s",outcome);
                break;
            }
            if(!strcmp(msg.topic,GATEWAY_STATE)){
                const bool valid=gateway_observe(&valve,(const char *)msg.payload,msg.length,
                                                 msg.retained,comm_service_now_ms());
                ESP_LOGI(TAG,"HMI_VALVE feedback=%s retained=%d",valid?"valid":"ignored",(int)msg.retained);
                comm_service_unlock();
                break;
            }
#endif
            if(!strcmp(msg.topic,WATER_TOPIC)){
                const uint64_t now=comm_service_now_ms();
                const bool ok=comm_adapter_on_mqtt_message(now,msg.topic,msg.payload,msg.length,msg.retained);
                const gmr_water_t w=gmr_water_read(now);
#ifdef CONFIG_HMI_GATEWAY_VALVE
                const bool active=valve.holding || valve.button || valve.release_pending;
                gateway_water(&valve,&w,msg.retained,now);
                const char *cancel=active && !valve.holding && !valve.button && !valve.release_pending?
                                   valve.hold_fault:NULL;
#endif
                comm_service_unlock();
#ifdef CONFIG_HMI_GATEWAY_VALVE
                if(cancel)ESP_LOGW(TAG,"HMI_HOLD cancelled=%s",cancel);
#endif
                if(ok)water_count++;
                if(!ok||water_count<=4||water_count%60==0)
                    ESP_LOGI(TAG,"HMI_WATER accepted=%u count=%u valid=%u leak=%u",
                             (unsigned)ok,water_count,(unsigned)w.valid,(unsigned)w.leak);
                break;
            }
#endif
            comm_adapter_on_mqtt_message(comm_service_now_ms(), msg.topic, msg.payload, msg.length, msg.retained);
            have_reply = comm_adapter_take_mqtt_reply(&reply);
            reply_generation = comm_mqtt_session_generation(&s_session);   /* same lock as the request */
        }
        comm_service_unlock();
        /* Named-operation reply: QoS 0, never retained, sent right away (not stored), so a reply can
         * never be delivered into a later session. */
        if (have_reply) {
            /* Fence: only into the session the request came from. A new session begins in MQTT_EVENT_CONNECTED on
             * this same client task, after this handler returns, so a reply cannot cross into it; an end of session
             * seen from the Wi-Fi side in between drops the reply here. */
            comm_service_lock();
            const bool still = comm_mqtt_session_reply_valid(&s_session, reply_generation);
            comm_service_unlock();
            if (!still) break;
            if (esp_mqtt_client_publish(ev->client, reply.topic, reply.payload, (int)reply.length, 0, 0) < 0)
                ESP_LOGW(TAG, "a named-operation reply could not be sent");
        }
        /* Apply only after the immediate staged reply, on this same client task.
         * A disconnect during storage I/O revokes the adapter fence. */
        if (have_reply && comm_service_manifest_apply_pending(&reply)) {
            comm_service_lock();
            const bool still = comm_mqtt_session_reply_valid(&s_session, reply_generation);
            comm_service_unlock();
            if (still && esp_mqtt_client_publish(ev->client, reply.topic, reply.payload, (int)reply.length, 0, 0) < 0)
                ESP_LOGW(TAG, "manifest outcome could not be sent");
        }
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        session_lost(false, 0);
        ESP_LOGW(TAG, "MQTT down, last Wi-Fi RSSI=%ld (0 unknown)",
                 (long)comm_mqtt_driver_rssi());
        break;
    case MQTT_EVENT_ERROR:
        comm_service_lock();
        if (atomic_load(&s_broker_connected) && ev->error_handle &&
            ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT)
            s_history.pending_errno = ev->error_handle->esp_transport_sock_errno;
        comm_service_unlock();
        ESP_LOGW(TAG, "client error (type %d)", ev->error_handle ? (int)ev->error_handle->error_type : -1);
        break;
    default:
        break;
    }
}

static bool mqtt_create(void)
{
    const comm_network_t *net = &s_settings->net;
    if (net->mqtt_client_id[0]) {
        snprintf(s_client_id, sizeof s_client_id, "%s", net->mqtt_client_id);
    } else {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(s_client_id, sizeof s_client_id, "hmi-%02x%02x%02x", mac[3], mac[4], mac[5]);
    }
#ifdef CONFIG_HMI_HA_REGENERATION
    ha_action_topics(&ha,s_client_id);
#endif
    if(s_client_id[0] && !strpbrk(s_client_id,"/+#")){
        snprintf(view_topic,sizeof view_topic,"hmi/%s/cabinet/v1/view",s_client_id);
        snprintf(feedback_topic,sizeof feedback_topic,"hmi/%s/cabinet/v1/feedback",s_client_id);
#ifdef HMI_CABINET_MQTT_COMMANDS
        cab_topics(s_client_id);
#endif
    }
    esp_mqtt_client_config_t cfg = {0};
    cfg.broker.address.uri = net->mqtt_uri;
    cfg.credentials.client_id = s_client_id;
    if (net->mqtt_user[0]) {
        cfg.credentials.username = net->mqtt_user;
        if (net->mqtt_pass[0]) cfg.credentials.authentication.password = net->mqtt_pass;
    }
    cfg.session.keepalive = 30;
    cfg.session.disable_clean_session = false;      /* every session starts clean and subscribes again */
    cfg.network.reconnect_timeout_ms = 5000;
    if (comm_service_manifest_enabled()) cfg.task.stack_size = 12288;
    /* Keep all supported MQTT 3.1.1 publishes on the nonblocking path.
     * Allow five fixed-header bytes, topic length and a packet id. */
    cfg.buffer.size = COMM_MQTT_ENERGY_PAYLOAD + COMM_TOPIC_MAX + 9;
    cfg.buffer.out_size = 1024;
    if (!strncmp(net->mqtt_uri, "mqtts://", 8)) {
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
#else
        ESP_LOGW(TAG, "mqtts needs the certificate bundle; not started");
        return false;
#endif
    }
    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) return false;
    if (esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event, NULL) != ESP_OK ||
        esp_mqtt_client_start(s_client) != ESP_OK) {
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        return false;
    }
    return true;
}

static void cabinet_view_tick(void)
{
    if(atomic_load(&s_broker_connected) && atomic_load(&view_ready) &&
       (gmr_cabinet_active() || atomic_load(&view_sent)) && !atomic_exchange(&view_pending,true)){
        esp_mqtt_event_t e={.client=s_client,.event_id=MQTT_USER_EVENT,.msg_id=CAB_VIEW_EVENT};
        if(esp_mqtt_dispatch_custom_event(s_client,&e)!=ESP_OK)atomic_store(&view_pending,false);
    }
}

/* Station recovery is owned by the default event loop, including initial MQTT
 * client creation. An existing MQTT client handles its own socket reconnects. */
static ESP_EVENT_DEFINE_BASE(COMM_RETRY_EVENT);
typedef enum { LINK_IDLE, LINK_WAIT_BOOT, LINK_PROBE, LINK_CLIENT, LINK_START_RADIO, LINK_WAIT_START } link_step_t;
enum { RADIO_OUTAGE_MS=180000, RADIO_COOLDOWN_MS=900000 };
static uint64_t radio_deadline, radio_allowed;
static link_step_t s_step;
static bool s_station_started;
static atomic_uint s_due_ms;
static atomic_bool s_posted, s_starting;
static uint32_t s_client_attempt;

static void schedule_link(link_step_t step, uint32_t delay_ms)
{
    s_step = step;
    /* Only short relative deadlines, compared modulo 2^32. Zero disarms. */
    const uint32_t due = (uint32_t)comm_service_now_ms() + delay_ms;
    atomic_store(&s_due_ms, step == LINK_IDLE ? 0 : (due ? due : 1));
}

static bool link_due(void)
{
    const uint32_t due = atomic_load(&s_due_ms);
    return due && (int32_t)((uint32_t)comm_service_now_ms() - due) >= 0;
}

/* Existing 500 ms timer. No network calls, waits or repeated posts while
 * the loop is busy. A failed post leaves the deadline eligible next tick. */
void comm_mqtt_driver_tick(void)
{
    cabinet_view_tick();
    if (!link_due() || atomic_load(&s_starting) || atomic_exchange(&s_posted, true)) return;
    if (esp_event_post(COMM_RETRY_EVENT, 0, NULL, 0, 0) != ESP_OK)
        atomic_store(&s_posted, false);
}

static void retry_wifi(void)
{
    schedule_link(LINK_PROBE, comm_mqtt_reconnect_delay_ms(s_wifi_attempt));
    if (s_wifi_attempt < 5) ++s_wifi_attempt;
}

static void join_result(esp_err_t result)
{
    if (result == ESP_OK) {
        schedule_link(LINK_PROBE, 30000);
    } else {
        ESP_LOGW(TAG, "Wi-Fi join request failed (%d)", (int)result);
        retry_wifi();
    }
}

static void ensure_client(void)
{
    if (s_client || mqtt_create()) {
        s_client_attempt = 0;
        schedule_link(LINK_IDLE, 0);
    } else {
        const uint32_t delay = comm_mqtt_reconnect_delay_ms(s_client_attempt);
        if (s_client_attempt < 5) ++s_client_attempt;
        ESP_LOGW(TAG, "MQTT client creation failed, retry in %lu ms", (unsigned long)delay);
        schedule_link(LINK_CLIENT, delay);
    }
}

static void station_has_ip(void)
{
    radio_deadline=0;
    comm_service_lock();
    ++s_wifi_generation;
    s_next_rssi_ms = 0;
    s_wifi_ready = true;
    /* A running client can finish a new connection before GOT_IP is
     * processed. session_lost() invalidates the old generation first. */
    if (comm_mqtt_session_active(&s_session)) atomic_store(&s_broker_connected, true);
    comm_service_unlock();
    s_wifi_attempt = 0;
    ensure_client();
}

static bool station_address_ready(void)
{
    esp_netif_ip_info_t ip;
    return esp_netif_is_netif_up(s_netif) &&
           esp_netif_get_ip_info(s_netif, &ip) == ESP_OK && ip.ip.addr;
}

static bool station_connected(void)
{
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK && station_address_ready();
}

/* Only an unassociated station can enter recovery. Never stop the netif,
 * destroy the MQTT client, or erase the in-RAM station configuration. */
static void join_or_recover(void)
{
    const uint64_t now=comm_service_now_ms();
    if(!radio_deadline)radio_deadline=now+RADIO_OUTAGE_MS;
    if(atomic_exchange(&radio_busy,true)){
        schedule_link(LINK_PROBE,1000);
        return;
    }
    if(!s_wifi_ready && now>=radio_deadline && now>=radio_allowed){
        radio_allowed=now+RADIO_COOLDOWN_MS;
        atomic_store(&radio_try_s,(unsigned)(now/1000));
        const esp_err_t err=esp_wifi_stop();
        if(err==ESP_OK){
            s_station_started=false;
            ++radio_restarts;
            ESP_LOGW(TAG,"HMI_NET radio stopped after prolonged disassociation");
            /* Prefer the STOP notification. Also recover if it was dropped. */
            schedule_link(LINK_START_RADIO,3000);
            return;
        }
        ESP_LOGW(TAG,"HMI_NET radio stop failed (%d)",(int)err);
    }
    join_result(esp_wifi_connect());
    atomic_store(&radio_busy,false);
}

static void station_started(void)
{
    if(s_station_started)return;
    s_station_started=true;
    s_wifi_attempt=0;
    radio_deadline=comm_service_now_ms()+RADIO_OUTAGE_MS;
    if(s_step==LINK_WAIT_START){
        if(esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK)ESP_LOGW(TAG,"Wi-Fi power policy unavailable");
        atomic_store(&radio_busy,false);
        ESP_LOGI(TAG,"HMI_NET radio started");
    }
    join_result(esp_wifi_connect());
}

/* Arm before starting so an immediate START can replace the deadline.
 * A slow or failed start must never trigger a speculative join. */
static esp_err_t start_initial_radio(void)
{
    atomic_store(&s_starting, true);
    schedule_link(LINK_WAIT_BOOT, 5000);
    const esp_err_t result = esp_wifi_start();
    if (result != ESP_OK) schedule_link(LINK_IDLE, 0);
    atomic_store(&s_starting, false);
    return result;
}

static void check_link(void)
{
    if (!link_due()) return; /* IP acquired, station stopped or retry rescheduled */
    if (s_step == LINK_START_RADIO) {
        const esp_err_t err = esp_wifi_start();
        if (err == ESP_OK) {
            schedule_link(LINK_WAIT_START, 5000);
        } else {
            ESP_LOGW(TAG, "Wi-Fi start failed (%d)", (int)err);
            schedule_link(LINK_START_RADIO, 10000);
        }
        return;
    }
    if (s_step == LINK_WAIT_BOOT || s_step == LINK_WAIT_START) {
        station_started(); /* successful start without its event */
        return;
    }
    if (s_step == LINK_CLIENT) {
        ensure_client();
        return;
    }
    wifi_ap_record_t ap;
    const esp_err_t status = esp_wifi_sta_get_ap_info(&ap);
    if (status != ESP_OK) {
        if (status == ESP_ERR_WIFI_NOT_CONNECT) join_or_recover();
        else schedule_link(LINK_PROBE, 5000);
        return;
    }
    radio_deadline = 0;
    /* An associated station waiting for DHCP must not be cycled. */
    if (station_address_ready()) station_has_ip();
    else schedule_link(LINK_PROBE, 5000);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == COMM_RETRY_EVENT) {
        check_link();
        atomic_store(&s_posted, false);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_step != LINK_START_RADIO) station_started();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
        if (s_step == LINK_START_RADIO) {
            schedule_link(LINK_START_RADIO, 500);
        } else if (s_step != LINK_WAIT_START) {
            s_station_started = false;
            schedule_link(LINK_IDLE, 0);
            session_lost(true, 0);
        }
    } else if (!s_station_started) {
        return;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        radio_deadline=0;
        if (!s_wifi_ready) schedule_link(LINK_PROBE, 30000);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *lost = data;
        if(!radio_deadline || s_wifi_attempt==0)radio_deadline=comm_service_now_ms()+RADIO_OUTAGE_MS;
        session_lost(true, lost ? (int)lost->reason : 0);
        if (lost) ESP_LOGW(TAG, "Wi-Fi down, reason=%u RSSI=%d", (unsigned)lost->reason, (int)lost->rssi);
        retry_wifi();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        /* A delayed loss from a previous lease must not end a new session. */
        if (s_wifi_ready && !station_connected()) {
            session_lost(true, 0);
            schedule_link(LINK_PROBE, 5000);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        /* A late address event must not cancel an active reconnect. */
        if (station_connected()) station_has_ip();
    }
}

comm_error_t comm_mqtt_driver_start(const comm_settings_t *settings)
{
    if (s_settings) return COMM_OK;
    if (comm_network_validate(&settings->net) != COMM_OK) return COMM_ERR_NETWORK;
#ifdef CONFIG_HMI_GATEWAY_VALVE
    /* Do not send the dedicated account's password to a different or plain broker. */
    const comm_network_t *net=&settings->net;
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
    if(!strcmp(net->mqtt_user,CONFIG_HMI_PANEL_DEV_USER) &&
       !gateway_dev_panel(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER,net->mqtt_user,
                          CONFIG_HMI_PANEL_DEV_USER))return COMM_ERR_NETWORK;
#endif
    if(CONFIG_HMI_PANEL_MQTT_USER[0] && !strcmp(net->mqtt_user,CONFIG_HMI_PANEL_MQTT_USER) &&
       (!gateway_panel_identity(net->mqtt_uri,net->mqtt_user,CONFIG_HMI_PANEL_MQTT_USER) ||
        (strcmp(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER) &&
         strcmp(net->mqtt_uri,CONFIG_HMI_GATEWAY_BROKER ":8883"))))return COMM_ERR_NETWORK;
#endif
    s_settings = settings;
    comm_service_lock();
    comm_mqtt_session_init_manifest(&s_session, &settings->mapping, settings->named_prefix, comm_service_manifest_enabled());
    comm_service_unlock();

    if (esp_netif_init() != ESP_OK) goto fail;
    {
        const esp_err_t loop = esp_event_loop_create_default();
        if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) goto fail;   /* already created by the application */
    }
    s_netif = esp_netif_create_default_wifi_sta();
    if (!s_netif) goto fail;
    {
        wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&init) != ESP_OK) goto fail;
        s_wifi_inited = true;
    }
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK) goto fail;       /* credentials are not copied to flash */
    if (esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL) != ESP_OK) goto fail;
    s_handlers = true;
    if (esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL) != ESP_OK) goto fail;
    if (esp_event_handler_register(COMM_RETRY_EVENT, 0, wifi_event, NULL) != ESP_OK) goto fail;
    s_retry_registered = true;
    {
        wifi_config_t wc;
        memset(&wc, 0, sizeof wc);
        memcpy(wc.sta.ssid, settings->net.wifi_ssid, strlen(settings->net.wifi_ssid));
        memcpy(wc.sta.password, settings->net.wifi_pass, strlen(settings->net.wifi_pass));
        wc.sta.threshold.authmode = settings->net.wifi_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        /* Look at all matching APs on each join. No background scan or BSSID pinning. */
        wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        wc.sta.pmf_cfg.capable = true;
        wc.sta.pmf_cfg.required = false;
        if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
            esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) goto fail;
        /* Changing bandwidth on a running station can trigger association.
         * Configure it before STA_START makes the single connection request. */
        const esp_err_t bw = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
        if (bw != ESP_OK) ESP_LOGW(TAG, "Wi-Fi HT20 request failed (%d)", (int)bw);
        if (start_initial_radio() != ESP_OK) goto fail;
    }
    /* The wall panel is mains powered. Keep the station awake for live traffic. */
    if (esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK)
        ESP_LOGW(TAG, "Could not disable Wi-Fi modem sleep");
    ESP_LOGI(TAG, "Wi-Fi started; waiting for the network");
    return COMM_OK;

fail:
    /* Undo only what this function created, so a failed start leaves nothing running. */
    ESP_LOGW(TAG, "Wi-Fi could not be started");
    if (s_retry_registered) {
        esp_event_handler_unregister(COMM_RETRY_EVENT, 0, wifi_event);
        s_retry_registered = false;
    }
    if (s_handlers) {
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event);
        esp_event_handler_unregister(IP_EVENT, ESP_EVENT_ANY_ID, wifi_event);
        s_handlers = false;
    }
    if (s_wifi_inited) {
        esp_wifi_stop();
        esp_wifi_deinit();
        s_wifi_inited = false;
    }
    if (s_netif) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
    }
    s_station_started = false;
    schedule_link(LINK_IDLE, 0);
    atomic_store(&s_posted, false);
    s_settings = NULL;
    return COMM_ERR_DRIVER;
}

#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
enum { SCAN_LIMIT = 16, SCAN_BUSY = -2, SCAN_FAILED = -1 };
static portMUX_TYPE scan_lock = portMUX_INITIALIZER_UNLOCKED;
static int scan_result = SCAN_FAILED;
static char scan_names[SCAN_LIMIT][33];
/* Owned by the one scan worker; avoid allocating AP records on its stack. */
static wifi_ap_record_t scan_records[SCAN_LIMIT];

static void scan_wifi_task(void *arg)
{
    (void)arg;
    bool owns_wifi = false;
    bool started = false;
    int count = SCAN_FAILED;
    const esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) goto done;

    wifi_mode_t mode;
    const esp_err_t current = esp_wifi_get_mode(&mode);
    if (current == ESP_ERR_WIFI_NOT_INIT) {
        if (esp_netif_init() != ESP_OK) goto done;
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        config.nvs_enable = 0;
        if (esp_wifi_init(&config) != ESP_OK) goto done;
        owns_wifi = true;
        if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
            esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
            esp_wifi_start() != ESP_OK) goto done;
        started = true;
    } else if (current != ESP_OK || (mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA)) {
        goto done;
    }
    if (esp_wifi_scan_start(NULL, true) != ESP_OK) goto done;
    uint16_t entries = SCAN_LIMIT;
    if (esp_wifi_scan_get_ap_records(&entries, scan_records) != ESP_OK) {
        esp_wifi_clear_ap_list();
        goto done;
    }
    count = 0;
    for (uint16_t i = 0; i < entries; ++i) {
        const unsigned char *ssid = scan_records[i].ssid;
        size_t length = 0;
        while (length < 32 && ssid[length] >= 32 && ssid[length] <= 126) ++length;
        if (!length || ssid[length]) continue;
        bool duplicate = false;
        for (int j = 0; j < count; ++j)
            if (!strcmp(scan_names[j], (const char *)ssid)) duplicate = true;
        if (duplicate) continue;
        memcpy(scan_names[count], ssid, length + 1);
        ++count;
    }

done:
    if (started) esp_wifi_stop();
    if (owns_wifi) esp_wifi_deinit();
    portENTER_CRITICAL(&scan_lock);
    scan_result = count;
    atomic_store(&radio_busy,false);
    portEXIT_CRITICAL(&scan_lock);
    vTaskDelete(NULL);
}

bool comm_service_wifi_connected(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0;
}

int comm_service_wifi_scan(bool start, char (*ssids)[33], size_t capacity)
{
    portENTER_CRITICAL(&scan_lock);
    if (!start || scan_result == SCAN_BUSY) {
        int result = scan_result;
        if (result > 0) {
            if ((size_t)result > capacity) result = (int)capacity;
            if (result && ssids) memcpy(ssids, scan_names, (size_t)result * sizeof *ssids);
        }
        portEXIT_CRITICAL(&scan_lock);
        return result;
    }
    if(atomic_exchange(&radio_busy,true)){
        portEXIT_CRITICAL(&scan_lock);
        return SCAN_FAILED;
    }
    scan_result = SCAN_BUSY;
    portEXIT_CRITICAL(&scan_lock);
    if (xTaskCreate(scan_wifi_task, "wifi_scan", 4096, NULL, 3, NULL) == pdPASS)
        return SCAN_BUSY;
    portENTER_CRITICAL(&scan_lock);
    scan_result = SCAN_FAILED;
    atomic_store(&radio_busy,false);
    portEXIT_CRITICAL(&scan_lock);
    return SCAN_FAILED;
}
#endif
