/* Commissioned panel only. Shared state is protected by comm_service_lock.
 * Only the MQTT task publishes, once, outside that lock. */
#include "../src/ha_action.h"
enum { HA_ACTION_EVENT=0x4841 };
static ha_action_t ha;
static ha_action_t service_actions[4]={{.slot=1},{.slot=2},{.slot=3},{.slot=4}};
static ha_log_t service_log;
static int ha_sub=-1;

static void ha_disconnect(void)
{
    ha_sub=-1;
    ha_action_disconnect(&ha);
    for(unsigned i=0;i<4;i++)ha_action_disconnect(&service_actions[i]);
    service_log=(ha_log_t){0};
}

static bool ha_connected(void)
{
    return s_client && s_wifi_ready && atomic_load(&s_broker_connected) && ha.subscribed;
}

static bool ha_allowed(const ha_action_t *a,uint64_t now)
{
    if(!ha_connected())return false;
    return !a->slot || (ha_log_fresh(&service_log,now) && (service_log.mask&(1u<<(a->slot-1))));
}

static bool ha_status(ha_action_t *a,comm_action_result_t *out,ha_log_t *history)
{
    if(!out || !comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    out->ready=ha_action_ready(a,&w,now) && ha_allowed(a,now);
    out->state=a->state;
    memcpy(out->request_id,a->id,sizeof a->id);
    if(history)*history=ha_connected() && ha_log_fresh(&service_log,now)?service_log:(ha_log_t){0};
    comm_service_unlock();
    return true;
}

bool comm_service_regeneration_status(comm_action_result_t *out)
{
    return ha_status(&ha,out,NULL);
}

bool comm_service_maintenance_status(unsigned slot,comm_action_result_t *out,ha_log_t *history)
{
    return slot>=1 && slot<=4 && ha_status(&service_actions[slot-1],out,history);
}

static bool ha_submit(ha_action_t *a,uint64_t utc_ms)
{
    if(!comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    uint8_t bytes[16];
    char id[33];
    esp_fill_random(bytes,sizeof bytes);
    for(unsigned i=0;i<16;i++)snprintf(id+2*i,3,"%02x",(unsigned)bytes[i]);
    bool ok=ha_allowed(a,now) && ha_action_queue(a,&w,now,utc_ms,id);
    if(ok){
        esp_mqtt_event_t event={.client=s_client,.event_id=MQTT_USER_EVENT,.msg_id=HA_ACTION_EVENT+(int)a->slot};
        if(esp_mqtt_dispatch_custom_event(s_client,&event)!=ESP_OK){
            a->state=COMM_ACTION_REJECTED;
            ok=false;
        }
    }
    comm_service_unlock();
    return ok;
}

bool comm_service_regeneration_submit(uint64_t utc_ms)
{
    return ha_submit(&ha,utc_ms);
}

bool comm_service_maintenance_submit(unsigned slot,uint64_t utc_ms)
{
    return slot>=1 && slot<=4 && ha_submit(&service_actions[slot-1],utc_ms);
}

static void ha_receive(const char *payload,size_t length,bool retained,uint64_t now)
{
    if(ha_log_read(&service_log,payload,length,retained,now))return;
    ha_action_result(&ha,payload,length,retained,now);
    for(unsigned i=0;i<4;i++)ha_action_result(&service_actions[i],payload,length,retained,now);
}

static void ha_dispatch(esp_mqtt_client_handle_t client,unsigned slot)
{
    ha_action_t *a=slot?&service_actions[slot-1]:&ha;
    char frame[160];
    comm_service_lock();
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    const bool send=client==s_client && ha_allowed(a,now) && ha_action_take(a,&w,now,frame,sizeof frame);
    comm_service_unlock();
    if(send && esp_mqtt_client_publish(client,ha.request_topic,frame,0,0,0)<0){
        comm_service_lock();
        if(a->state==COMM_ACTION_SENT)a->state=COMM_ACTION_UNKNOWN;
        comm_service_unlock();
    }
}
