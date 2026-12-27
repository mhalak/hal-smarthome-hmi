/* Commissioned panel only. Shared state is protected by comm_service_lock.
 * Only the MQTT task publishes, once, outside that lock. */
#include "../src/ha_action.h"
enum { HA_ACTION_EVENT=0x4841 };
static ha_action_t ha;
static int ha_sub=-1;

static void ha_disconnect(void)
{
    ha_sub=-1;
    ha_action_disconnect(&ha);
}

static bool ha_connected(void)
{
    return s_client && s_wifi_ready && atomic_load(&s_broker_connected) && ha.subscribed;
}

bool comm_service_regeneration_status(comm_action_result_t *out)
{
    if(!out || !comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    out->ready=ha_action_ready(&ha,&w,now) && ha_connected();
    out->state=ha.state;
    memcpy(out->request_id,ha.id,sizeof ha.id);
    comm_service_unlock();
    return true;
}

bool comm_service_regeneration_submit(uint64_t utc_ms)
{
    if(!comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    uint8_t bytes[16];
    char id[33];
    esp_fill_random(bytes,sizeof bytes);
    for(unsigned i=0;i<16;i++)snprintf(id+2*i,3,"%02x",(unsigned)bytes[i]);
    bool ok=ha_connected() && ha_action_queue(&ha,&w,now,utc_ms,id);
    if(ok){
        esp_mqtt_event_t event={.client=s_client,.event_id=MQTT_USER_EVENT,.msg_id=HA_ACTION_EVENT};
        if(esp_mqtt_dispatch_custom_event(s_client,&event)!=ESP_OK){
            ha.state=COMM_ACTION_REJECTED;
            ok=false;
        }
    }
    comm_service_unlock();
    return ok;
}

static void ha_dispatch(esp_mqtt_client_handle_t client)
{
    char frame[160];
    comm_service_lock();
    const uint64_t now=comm_service_now_ms();
    const gmr_water_t w=gmr_water_read(now);
    const bool send=client==s_client && ha_connected() && ha_action_take(&ha,&w,now,frame,sizeof frame);
    comm_service_unlock();
    if(send && esp_mqtt_client_publish(client,ha.request_topic,frame,0,0,0)<0){
        comm_service_lock();
        if(ha.state==COMM_ACTION_SENT)ha.state=COMM_ACTION_UNKNOWN;
        comm_service_unlock();
    }
}
