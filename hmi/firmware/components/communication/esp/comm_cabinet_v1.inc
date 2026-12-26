/* Included by the commissioned MQTT transport. Only the MQTT task publishes.
 * Frame layout is shared with the gateway. Bytes 0..13 identify the popup,
 * 14..21 are an opaque ticket, 22 is the bit and 23 is the message kind. */
#include "comm_cabinet.h"
enum { CAB_EVENT=0x4342, CAB_SIZE=24, CAB_COMMAND=0, CAB_OFFER=1,
       CAB_ACCEPTED=2, CAB_REJECTED=3, CAB_QUEUE_MS=750, CAB_CONFIRM_MS=8000,
       CAB_FRESH_MS=1500, CAB_TICKET_MS=2000 };
static char cab_result_topic[COMM_TOPIC_MAX],cab_command_topic[COMM_TOPIC_MAX];
static int cab_result_sub=-1;
static bool cab_authorized,cab_subscribed;
static atomic_uint cab_epoch;
static struct {
    unsigned epoch;
    uint16_t relay;
    char address[12];
    uint8_t offer[CAB_SIZE],request[CAB_SIZE];
    uint64_t offered_ms,command_ms;
    bool queued,consumed;
    comm_output_status_t status;
} cab;

static void cab_topics(const char *panel)
{
    snprintf(cab_result_topic,sizeof cab_result_topic,"hmi/%s/cabinet/v1/result",panel);
    snprintf(cab_command_topic,sizeof cab_command_topic,"hmi/%s/cabinet/v1/command",panel);
}

/* In v1 a legacy file can designate the protected Water path only. Ordinary
 * outputs have no compiled MQTT topic, even when an old profile is reused. */
#ifdef HMI_CABINET_ROUTES_FILE
#define CAB_OUTPUT(id,addr,base) {NULL,NULL,NULL}
#define CAB_WATER(id,addr,base) {id,addr,base "/state"}
static const struct {const char *id,*address,*topic;} cab_water_routes[]={
#include HMI_CABINET_ROUTES_FILE
};
#undef CAB_OUTPUT
#undef CAB_WATER
#endif

static bool cab_water_match(const char *id,const char *address,bool exact)
{
#ifdef HMI_CABINET_ROUTES_FILE
    if(!id || !address)return false;
    for(size_t i=0;i<sizeof cab_water_routes/sizeof cab_water_routes[0];++i){
        if(!cab_water_routes[i].id)continue;
        bool same_id=!strcmp(id,cab_water_routes[i].id);
        bool same_address=!strcmp(address,cab_water_routes[i].address);
        if(exact?(same_id && same_address && !strcmp(cab_water_routes[i].topic,GATEWAY_STATE)):
                 (same_id || same_address))return true;
    }
#else
    (void)id;(void)address;(void)exact;
#endif
    return false;
}

bool comm_cabinet_water(const char *id,const char *address)
{
    return cab_water_match(id,address,true);
}

static uint16_t cab_number(const char *id)
{
    if(!id || *id++!='R' || *id<'1' || *id>'9')return 0;
    unsigned value=0;
    while(*id){
        if(*id<'0' || *id>'9')return 0;
        value=value*10u+(unsigned)(*id++-'0');
        if(value>UINT16_MAX)return 0;
    }
    return (uint16_t)value;
}

static void cab_disconnect(void)
{
    cab_authorized=cab_subscribed=false;
    cab_result_sub=-1;
    cab.queued=false;
    cab.consumed=true;
    cab.status=OUTPUT_WAITING;
    memset(cab.offer,0,sizeof cab.offer);
    memset(cab.request,0,sizeof cab.request);
}

static bool cab_ack(int id,bool granted)
{
    if(id<=0 || id!=cab_result_sub)return false;
    cab_result_sub=-1;
    cab_subscribed=granted;
    return true;
}

/* Only the GUI task calls watch/read. Keep a copy of the popup identity
 * across a busy service lock. No offer or command is deferred with it. */
static struct {
    unsigned epoch;
    uint16_t relay;
    char address[sizeof cab.address];
} cab_pending_watch;

static void cab_apply_watch_locked(void)
{
    memset(&cab,0,sizeof cab);
    if(!cab_pending_watch.relay)return;
    cab.epoch=cab_pending_watch.epoch;
    cab.relay=cab_pending_watch.relay;
    strcpy(cab.address,cab_pending_watch.address);
    cab.status=OUTPUT_WAITING;
    cab_pending_watch.relay=0;
}

void comm_cabinet_watch(const char *id,const char *address)
{
    /* Closing invalidates a queued event even on lock contention. */
    cab_pending_watch.epoch=atomic_fetch_add(&cab_epoch,1)+1;
    cab_pending_watch.relay=0;
    if(address && *address && strlen(address)<sizeof cab.address && !cab_water_match(id,address,false)){
        cab_pending_watch.relay=cab_number(id);
        strcpy(cab_pending_watch.address,address);
    }
    if(!comm_service_running() || !comm_service_try_valve_lock())return;
    cab_apply_watch_locked();
    comm_service_unlock();
}

static bool cab_current(void)
{
    return cab.relay && cab.epoch==atomic_load(&cab_epoch);
}

static bool cab_watched(const char *id,const char *address)
{
    return cab_current() && cab_number(id)==cab.relay && address && !strcmp(cab.address,address);
}

static bool cab_online(void)
{
    return cab_authorized && cab_subscribed && atomic_load(&view_ready) && valve_ready();
}

static uint32_t cab_u32(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static bool cab_matches(const uint8_t *p,const gmr_cabinet_output_t *s)
{
    return cab_u32(p)==s->session && cab_u32(p+4)==s->revision &&
           cab_u32(p+8)==s->map_id && ((p[12]<<8)|p[13])==s->ids[0];
}

static bool cab_sample(uint64_t now,gmr_cabinet_output_t *s)
{
    return cab_current() && gmr_cabinet_sample(now,s) && (s->flags&GMR_CABINET_POPUP) &&
           s->ids[0]==cab.relay && (s->valid&1) && s->age_ms[0]<GMR_CABINET_EXPIRY_MS;
}

static bool cab_waiting(void)
{
    return cab.status==OUTPUT_PENDING || cab.status==OUTPUT_ACCEPTED;
}

static bool cab_fresh(const uint8_t *p,const gmr_cabinet_output_t *s)
{
    return cab_matches(p,s) && s->age_ms[0]<CAB_FRESH_MS && (s->on&1)==p[22];
}

/* Only the measurement can be between updates. The ticket, link, view
 * identity and displayed bit must still match, even for the gesture. */
static bool cab_live_offer(uint64_t now,const gmr_cabinet_output_t *s)
{
    return cab_online() && !cab.consumed && cab.offer[23]==CAB_OFFER &&
           now-cab.offered_ms<CAB_TICKET_MS && cab_matches(cab.offer,s) &&
           (s->on&1)==cab.offer[22];
}

static void cab_progress(uint64_t now,const gmr_cabinet_output_t *s)
{
    if(!cab_waiting())return;
    const uint64_t elapsed=now-cab.command_ms;
    if(elapsed>=(cab.queued?CAB_QUEUE_MS:CAB_CONFIRM_MS)){
        cab.status=cab.queued?OUTPUT_REJECTED:OUTPUT_UNCONFIRMED;
        cab.queued=false;
    }else if(cab.status==OUTPUT_ACCEPTED && s && cab_fresh(cab.request,s) &&
             elapsed>s->age_ms[0]){
        /* The age includes the round trip of the echoed view. An earlier
         * sample or a receipt alone cannot confirm a physical change. */
        cab.status=OUTPUT_OBSERVED;
    }
}

static bool cab_feedback(const char *topic,const void *payload,size_t len,bool retained)
{
    if(strcmp(topic,cab_result_topic))return false;
    const uint8_t *p=payload;
    const uint64_t now=comm_service_now_ms();
    if(!cab_online() || retained || !p || len!=CAB_SIZE || p[22]>1 || !cab_current())return true;
    cab_progress(now,NULL);
    if(p[23]==CAB_OFFER){
        gmr_cabinet_output_t s;
        if(cab_waiting() || (!cab_u32(p+14) && !cab_u32(p+18)) ||
           !cab_sample(now,&s) || !cab_fresh(p,&s) || !memcmp(p+14,cab.offer+14,8))return true;
        memcpy(cab.offer,p,CAB_SIZE);
        cab.offered_ms=now;
        cab.consumed=false;
    }else if(cab.status==OUTPUT_PENDING && !cab.queued && !memcmp(p,cab.request,23)){
        if(p[23]==CAB_ACCEPTED)cab.status=OUTPUT_ACCEPTED;
        if(p[23]==CAB_REJECTED)cab.status=OUTPUT_REJECTED;
    }
    return true;
}

static comm_output_t cab_read_locked(const char *id,const char *address,uint64_t now)
{
    comm_output_t out={.status=OUTPUT_UNMAPPED,.read_only=true};
    if(!cab_watched(id,address))return out;
    gmr_cabinet_output_t s;
    out.known=cab_sample(now,&s);
    if(out.known)out.session=s.session;
    out.on=out.known && (s.on&1);
    cab_progress(now,out.known?&s:NULL);
    const bool live=out.known && cab_live_offer(now,&s);
    out.read_only=!live || !cab_fresh(cab.offer,&s);
    if(cab_waiting() || cab.status==OUTPUT_REJECTED || cab.status==OUTPUT_UNCONFIRMED)
        out.status=cab.status;
    else if(!out.known)out.status=valve_ready()?OUTPUT_WAITING:OUTPUT_OFFLINE;
    else if(live && out.read_only)out.status=OUTPUT_REFRESHING;
    else if(cab.status==OUTPUT_OBSERVED && cab_fresh(cab.request,&s))out.status=OUTPUT_OBSERVED;
    else out.status=out.read_only?OUTPUT_READ_ONLY:OUTPUT_READY;
    return out;
}

comm_output_t comm_cabinet_read(const char *id,const char *address)
{
    if(!comm_service_running() || !comm_service_try_valve_lock())
        return (comm_output_t){.status=OUTPUT_OFFLINE,.read_only=true};
    if(cab_pending_watch.relay && cab_pending_watch.epoch==atomic_load(&cab_epoch) &&
       cab_pending_watch.relay==cab_number(id) && address && !strcmp(cab_pending_watch.address,address))
        cab_apply_watch_locked();
    comm_output_t out=cab_read_locked(id,address,comm_service_now_ms());
    comm_service_unlock();
    return out;
}

bool comm_cabinet_set(const char *id,const char *address,bool on,uint32_t session)
{
    if(!comm_service_running() || !comm_service_try_valve_lock())return false;
    uint64_t now=comm_service_now_ms();
    comm_output_t state=cab_read_locked(id,address,now);
    bool ok=s_client && session && session==state.session && !state.read_only && state.on!=on &&
            (state.status==OUTPUT_READY || state.status==OUTPUT_OBSERVED);
    if(ok){
        memcpy(cab.request,cab.offer,CAB_SIZE);
        cab.request[22]=on;
        cab.request[23]=CAB_COMMAND;
        cab.command_ms=now;
        cab.consumed=true;
        esp_mqtt_event_t e={.client=s_client,.event_id=MQTT_USER_EVENT,.msg_id=CAB_EVENT};
        ok=esp_mqtt_dispatch_custom_event(s_client,&e)==ESP_OK;
        cab.queued=ok;
        cab.status=ok?OUTPUT_PENDING:OUTPUT_REJECTED;
    }
    comm_service_unlock();
    return ok;
}

static void cab_dispatch(esp_mqtt_client_handle_t client)
{
    uint8_t packet[CAB_SIZE];
    comm_service_lock();
    if(!cab.queued){comm_service_unlock();return;}
    const unsigned epoch=cab.epoch;
    const uint64_t now=comm_service_now_ms();
    gmr_cabinet_output_t s;
    bool send=client==s_client && cab_online() && now-cab.command_ms<CAB_QUEUE_MS &&
              now-cab.offered_ms<CAB_TICKET_MS && cab_sample(now,&s) && cab_fresh(cab.offer,&s);
    cab.queued=false;
    if(send){
        memcpy(packet,cab.request,CAB_SIZE);
        cab.command_ms=now;
    }else cab.status=OUTPUT_REJECTED;
    comm_service_unlock();
    if(!send || epoch!=atomic_load(&cab_epoch))return;
    if(esp_mqtt_client_publish(client,cab_command_topic,(const char *)packet,CAB_SIZE,0,0)<0){
        comm_service_lock();
        if(epoch==cab.epoch && cab.status==OUTPUT_PENDING)cab.status=OUTPUT_UNCONFIRMED;
        comm_service_unlock();
    }
}
