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
#include "esp_timer.h"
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
static esp_timer_handle_t s_wifi_retry;
static uint32_t s_wifi_attempt;
static char s_client_id[COMM_CLIENT_ID_MAX + 1];
static esp_netif_t *s_netif;
static bool s_wifi_inited, s_handlers;
static bool s_wifi_ready; /* guarded by comm_service_lock() */
static uint32_t s_wifi_generation;
static int32_t s_rssi;
static uint64_t s_next_rssi_ms;
static atomic_bool s_broker_connected;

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
static bool valve_ready(void)
{
    return s_wifi_ready && atomic_load(&s_broker_connected) && valve.subscribed;
}

static void valve_status(comm_action_result_t *out)
{
    gateway_expire(&valve,comm_service_now_ms());
    const gmr_water_t w=gmr_water_read(comm_service_now_ms());
    const bool panel=w.protection==GMR_PROTECTION_ARMED &&
                      w.gateway.hmi_open_permitted==GMR_GUARD_YES;
    out->ready=valve_ready() && (!panel || (valve.result_ready && valve.known && !valve.on));
    if(valve.request_only)
        out->ready=out->ready && valve.result_ready && (!panel || (valve.known && !valve.on));
    out->state=gateway_completion_queued(&valve)?COMM_ACTION_QUEUED:valve.state;
    memcpy(out->request_id,valve_id,sizeof valve_id);
}

bool comm_service_action_status(comm_action_result_t *out)
{
    if(!out || !comm_service_running() || !comm_service_try_valve_lock())return false;
    valve_status(out);
    comm_service_unlock();
    return true;
}

bool comm_service_action_submit(comm_action_t kind,unsigned slot,comm_action_result_t *out)
{
    if(!out || slot || (kind<COMM_MAIN_VALVE_ON || kind>COMM_MAIN_VALVE_OPEN_PRESS) ||
       !comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    bool ok=valve_ready() && gateway_queue(&valve,&w,kind,now);
    if(ok){
        esp_mqtt_event_t event={.client=s_client,.event_id=MQTT_USER_EVENT};
        if(esp_mqtt_dispatch_custom_event(s_client,&event)!=ESP_OK){
            gateway_button_cancel(&valve);
            valve.state=COMM_ACTION_REJECTED;
            ok=false;
        }else if(kind==COMM_MAIN_VALVE_OPEN_PRESS || kind==COMM_MAIN_VALVE_OFF){
            uint8_t bytes[16];
            esp_fill_random(bytes,sizeof bytes);
            for(unsigned i=0;i<16;i++)snprintf(valve_id+2*i,3,"%02x",(unsigned)bytes[i]);
        }
        if(ok)valve_status(out);
    }
    comm_service_unlock();
    if(!ok && kind>=COMM_MAIN_VALVE_DISARM)
        ESP_LOGW(TAG,"HMI_VALVE button=rejected phase=%u",(unsigned)kind);
    return ok;
}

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
    const uint64_t queued_ms=phase?now-valve.button_time:0;
    const bool button=ready && gateway_button_take(&valve,&w,now,valve_id,utc_ms,frame,sizeof frame);
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
    const char *topic=PANEL_LIVE_REQUEST;
    const char *payload=button?frame:NULL;
#else
    const char *topic=button?PANEL_LIVE_REQUEST:GATEWAY_SET;
    const char *payload=button?frame:ready?gateway_take(&valve,&w,now):NULL;
#endif
    comm_service_unlock();
    if(!payload)return;
    const int rc=esp_mqtt_client_publish(client,topic,
                                         payload,strlen(payload),0,0);
    if(rc<0){
        comm_service_lock();
        if(button)gateway_button_cancel(&valve);
        if(valve.state==COMM_ACTION_SENT)valve.state=COMM_ACTION_UNKNOWN;
        comm_service_unlock();
    }
    if(!button || rc<0)ESP_LOGI(TAG,"HMI_VALVE publish=%s",rc<0?"failed":"sent");
    else if(phase!=COMM_MAIN_VALVE_HOLD || queued_ms>=250)
        ESP_LOGI(TAG,"HMI_VALVE button=%s queue_ms=%llu",
                 phase==COMM_MAIN_VALVE_OPEN_PRESS?"press":phase==COMM_MAIN_VALVE_HOLD?"hold":
                 phase==COMM_MAIN_VALVE_DISARM?"complete":"release",(unsigned long long)queued_ms);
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

/* Never hold the adapter lock across a Wi-Fi driver call. A disconnect
 * while sampling invalidates the response even if we already reconnected. */
int32_t comm_mqtt_driver_rssi(void)
{
    comm_service_lock();
    const uint64_t now = comm_service_now_ms();
    if (!s_wifi_ready || now < s_next_rssi_ms) {
        const int32_t cached = s_rssi;
        comm_service_unlock();
        return cached;
    }
    const uint32_t generation = s_wifi_generation;
    s_next_rssi_ms = now + 5000;
    comm_service_unlock();

    int dbm = 0;
    if (esp_wifi_sta_get_rssi(&dbm) != ESP_OK) dbm = 0;
    comm_service_lock();
    if (generation == s_wifi_generation) s_rssi = dbm;
    const int32_t sampled = s_rssi;
    comm_service_unlock();
    return sampled;
}

/* The network or broker connection is gone: the session ends and the adapter is told. */
static void session_lost(bool wifi_lost)
{
    comm_service_lock();
    atomic_store(&s_broker_connected, false);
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
    gateway_disconnect(&valve);
    valve_sub=result_sub=-1;
#endif
#if HMI_WATER_LIVE
    gmr_water_disconnect();
#endif
    comm_adapter_on_mqtt_connection(comm_service_now_ms(), false);
    comm_service_unlock();
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
    switch ((esp_mqtt_event_id_t)id) {
#ifdef CONFIG_HMI_GATEWAY_VALVE
    case MQTT_USER_EVENT:
        valve_dispatch(ev->client);
        break;
#endif
    case MQTT_EVENT_CONNECTED: {
        comm_service_lock();
#ifdef CONFIG_HMI_GATEWAY_VALVE
        gateway_disconnect(&valve);
        valve_sub=result_sub=-1;
#endif
        atomic_store(&s_broker_connected, s_wifi_ready);
        comm_mqtt_session_begin(&s_session);
        const int n = comm_mqtt_session_topic_count(&s_session);
        comm_service_unlock();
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
            comm_service_lock();
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
            valve.request_only=true;
#endif
            result_sub=result;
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
#if HMI_WATER_LIVE
#ifdef CONFIG_HMI_GATEWAY_VALVE
            if(!strcmp(msg.topic,PANEL_LIVE_RESULT)){
                gateway_receipt(&valve,valve_id,msg.payload,msg.length,msg.retained,comm_service_now_ms());
                comm_service_unlock();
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
                gateway_water(&valve,&w,msg.retained,now);
#endif
                comm_service_unlock();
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
        session_lost(false);
        break;
    case MQTT_EVENT_ERROR:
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
    cfg.buffer.size = 1024;                         /* larger payloads arrive as fragments */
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

static void wifi_retry_cb(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        session_lost(true);                          /* the broker connection cannot outlive the link */
        esp_timer_stop(s_wifi_retry);
        esp_timer_start_once(s_wifi_retry, (uint64_t)comm_mqtt_reconnect_delay_ms(s_wifi_attempt++) * 1000ull);
    } else if ((base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) ||
               (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP)) {
        session_lost(true);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        comm_service_lock();
        s_wifi_ready = true;
        comm_service_unlock();
        s_wifi_attempt = 0;
        if (!s_client && !mqtt_create()) ESP_LOGW(TAG, "MQTT client not started");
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

    const esp_timer_create_args_t timer = {.callback = wifi_retry_cb, .name = "comm_wifi"};
    if (esp_timer_create(&timer, &s_wifi_retry) != ESP_OK) goto fail;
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
    {
        wifi_config_t wc;
        memset(&wc, 0, sizeof wc);
        memcpy(wc.sta.ssid, settings->net.wifi_ssid, strlen(settings->net.wifi_ssid));
        memcpy(wc.sta.password, settings->net.wifi_pass, strlen(settings->net.wifi_pass));
        wc.sta.threshold.authmode = settings->net.wifi_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        wc.sta.pmf_cfg.capable = true;
        wc.sta.pmf_cfg.required = false;
        if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK ||
            esp_wifi_start() != ESP_OK) goto fail;
    }
    ESP_LOGI(TAG, "Wi-Fi started; waiting for the network");
    return COMM_OK;

fail:
    /* Undo only what this function created, so a failed start leaves nothing running. */
    ESP_LOGW(TAG, "Wi-Fi could not be started");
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
    if (s_wifi_retry) {
        esp_timer_delete(s_wifi_retry);
        s_wifi_retry = NULL;
    }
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
    scan_result = SCAN_BUSY;
    portEXIT_CRITICAL(&scan_lock);
    if (xTaskCreate(scan_wifi_task, "wifi_scan", 4096, NULL, 3, NULL) == pdPASS)
        return SCAN_BUSY;
    portENTER_CRITICAL(&scan_lock);
    scan_result = SCAN_FAILED;
    portEXIT_CRITICAL(&scan_lock);
    return SCAN_FAILED;
}
#endif
