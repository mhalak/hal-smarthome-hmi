/* Included only by the commissioned MQTT transport. The GUI can select
 * one compiled route. No topic or publish payload comes from the inventory. */
#include "comm_cabinet.h"
typedef struct {const char *id,*address,*state,*set;bool water;} cab_route_t;
#define CAB_OUTPUT(id,addr,base) {id,addr,base "/state",base "/set",false}
#define CAB_WATER(id,addr,base) {id,addr,base "/state",NULL,true}
static const cab_route_t cab_routes[]={
#include HMI_CABINET_ROUTES_FILE
};
#undef CAB_OUTPUT
#undef CAB_WATER

enum { CAB_EVENT=0x4342, CAB_FRESH_MS=15000, CAB_EXPIRE_MS=60000, CAB_ACK_MS=8000 };
static _Atomic(const cab_route_t *) cab_wanted;
static atomic_uint cab_epoch;
static bool cab_authorized;
/* All mutable fields below are guarded by comm_service_lock. */
static struct {
    const cab_route_t *active;
    unsigned epoch;
    int sub;
    bool subscribed,valid,retained,on,queued,target;
    uint64_t sample_ms,command_ms;
    comm_output_status_t status;
} output;

static const cab_route_t *cab_route(const char *id,const char *addr)
{
    if(!id || !addr)return NULL;
    for(size_t i=0;i<sizeof cab_routes/sizeof cab_routes[0];i++){
        const cab_route_t *r=cab_routes+i;
        if(strcmp(id,r->id) || strcmp(addr,r->address))continue;
        if(strpbrk(r->state,"+# "))return NULL;
        if(r->water)return !strcmp(r->state,GATEWAY_STATE)?r:NULL;
        return strcmp(r->state,GATEWAY_STATE) && strcmp(r->set,GATEWAY_SET)?r:NULL;
    }
    return NULL;
}

bool comm_cabinet_water(const char *id,const char *address)
{
    const cab_route_t *r=cab_route(id,address);
    return r && r->water;
}

static void cab_disconnect(void)
{
    memset(&output,0,sizeof output);
    cab_authorized=false;
}

static bool cab_online(void)
{
    return cab_authorized && valve_ready();
}

static bool cab_wake(void)
{
    if(!s_client)return false;
    esp_mqtt_event_t e={.client=s_client,.event_id=MQTT_USER_EVENT,.msg_id=CAB_EVENT};
    return esp_mqtt_dispatch_custom_event(s_client,&e)==ESP_OK;
}

void comm_cabinet_watch(const char *id,const char *address)
{
    const cab_route_t *r=cab_route(id,address);
    if(r && r->water)r=NULL;
    /* Revocation also works if a UI lock attempt or queue insertion fails. */
    atomic_store(&cab_wanted,r);
    atomic_fetch_add(&cab_epoch,1);
    if(!comm_service_running() || !comm_service_try_valve_lock())return;
    if(cab_online() && (output.active || r))cab_wake();
    comm_service_unlock();
}

static bool cab_current(void)
{
    return output.active && output.active==atomic_load(&cab_wanted) &&
           output.epoch==atomic_load(&cab_epoch);
}

static bool cab_ack(int id,bool granted)
{
    if(!output.active || output.sub<=0 || output.sub!=id)return false;
    output.sub=-1;
    output.subscribed=granted && cab_current();
    output.status=output.subscribed?OUTPUT_WAITING:OUTPUT_REJECTED;
    return true;
}

static void cab_expire(uint64_t now)
{
    if(output.status==OUTPUT_PENDING && now-output.command_ms>=(output.queued?750:CAB_ACK_MS)){
        output.status=output.queued?OUTPUT_REJECTED:OUTPUT_UNCONFIRMED;
        output.queued=false;
    }
    if(output.valid && now-output.sample_ms>=CAB_EXPIRE_MS){
        output.valid=false;
        if(output.status==OUTPUT_READY || output.status==OUTPUT_OBSERVED)output.status=OUTPUT_WAITING;
    }
}

static bool cab_feedback(const char *topic,const void *p,size_t n,bool retained)
{
    if(!output.active || strcmp(topic,output.active->state))return false;
    if(!cab_online() || !cab_current() || !output.subscribed)return true;
    const uint64_t now=comm_service_now_ms();
    cab_expire(now);
    /* A retained value is a hint from a newly subscribed route only. */
    if(retained && (output.valid || output.status!=OUTPUT_WAITING))return true;
    const char *v=p;
    if(!p || n!=1 || (*v!='0' && *v!='1')){
        output.valid=false;
        output.queued=false;
        output.status=output.status==OUTPUT_PENDING?OUTPUT_UNCONFIRMED:OUTPUT_WAITING;
        return true;
    }
    output.valid=true;
    output.on=*v=='1';
    output.sample_ms=now;
    output.retained=retained;
    if(output.status==OUTPUT_PENDING){
        if(output.queued){
            output.queued=false;
            output.status=OUTPUT_REJECTED;
        }else if(!retained && output.on==output.target)output.status=OUTPUT_OBSERVED;
    }else if(output.status!=OUTPUT_UNCONFIRMED && output.status!=OUTPUT_REJECTED){
        output.status=OUTPUT_READY;
    }
    return true;
}

comm_output_t comm_cabinet_read(const char *id,const char *address)
{
    const cab_route_t *r=cab_route(id,address);
    if(!r || r->water)return (comm_output_t){.status=OUTPUT_UNMAPPED};
    comm_output_t state={.status=OUTPUT_OFFLINE};
    if(!comm_service_running() || !comm_service_try_valve_lock())return state;
    if(cab_online() && r==atomic_load(&cab_wanted)){
        if(!cab_current()){
            state.status=OUTPUT_WAITING;
            cab_wake();
        }else{
            uint64_t now=comm_service_now_ms();
            cab_expire(now);
            state.status=output.status;
            state.on=output.on;
            state.known=output.valid && !output.retained && now-output.sample_ms<CAB_FRESH_MS;
            state.cached=output.valid && !state.known;
            if(state.status==OUTPUT_OBSERVED && !state.known)state.status=OUTPUT_READY;
        }
    }
    comm_service_unlock();
    return state;
}

bool comm_cabinet_set(const char *id,const char *address,bool on,uint32_t session)
{
    if(session)return false; /* Legacy outputs have no feedback session. */
    const cab_route_t *r=cab_route(id,address);
    if(!r || r->water || !comm_service_running() || !comm_service_try_valve_lock())return false;
    const uint64_t now=comm_service_now_ms();
    cab_expire(now);
    bool ok=cab_online() && cab_current() && r==output.active && output.valid &&
            output.subscribed && output.on!=on &&
            (output.status==OUTPUT_READY || output.status==OUTPUT_OBSERVED);
    if(ok){
        output.status=OUTPUT_PENDING;
        output.command_ms=now;
        output.target=on;
        output.queued=cab_wake();
        if(!output.queued){output.status=OUTPUT_REJECTED;ok=false;}
    }
    comm_service_unlock();
    return ok;
}

/* Network calls run on the MQTT task, outside the adapter lock. */
static void cab_dispatch(esp_mqtt_client_handle_t client)
{
    comm_service_lock();
    if(client!=s_client || !cab_online()){comm_service_unlock();return;}
    const unsigned epoch=atomic_load(&cab_epoch);
    const cab_route_t *next=atomic_load(&cab_wanted);
    if(!cab_current()){
        const cab_route_t *old=output.active;
        memset(&output,0,sizeof output);
        output.active=next;
        output.epoch=epoch;
        output.status=OUTPUT_WAITING;
        comm_service_unlock();
        if(old)esp_mqtt_client_unsubscribe(client,old->state);
        if(next){
            int id=esp_mqtt_client_subscribe_single(client,next->state,0);
            comm_service_lock();
            if(output.active==next && epoch==output.epoch){
                output.sub=id;
                if(id<=0)output.status=OUTPUT_REJECTED;
            }
            comm_service_unlock();
        }
        return;
    }
    cab_expire(comm_service_now_ms());
    bool send=output.queued && output.status==OUTPUT_PENDING && output.subscribed &&
              output.valid && output.on!=output.target && cab_current();
    bool target=output.target;
    output.queued=false;
    comm_service_unlock();
    if(!send || !next || !next->set || epoch!=atomic_load(&cab_epoch))return;
    if(esp_mqtt_client_publish(client,next->set,target?"1":"0",1,0,0)<0){
        comm_service_lock();
        if(epoch==output.epoch && output.status==OUTPUT_PENDING)output.status=OUTPUT_UNCONFIRMED;
        comm_service_unlock();
    }
}
