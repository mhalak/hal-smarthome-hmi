#include "cabinet_details.h"
#include "cabinet_control.h"
#include <stdio.h>

enum { BLUE=0x6ED2F7, WHITE=0xEDF3F7, PURPLE=0xB5ABFF, RED=0xFF918B, GOLD=0xFFBF67 };
static hmi_popup_config_t spec;
static size_t used;
static const cab_record_t *visible_relay;

const cab_record_t *cabinet_popup_relay(const hmi_popup_t *popup)
{
    return hmi_popup_visible(popup)?visible_relay:NULL;
}

static void add(hmi_popup_kind_t kind,const char *label,const char *value,uint32_t color)
{
    if(!value || !*value || used==HMI_POPUP_MAX_ROWS)return;
    spec.rows[used++]=(hmi_popup_row_t){.kind=kind,.name=label,.value=value,.color=color};
}

static const char *answer(cab_answer_t v)
{
    return v==CAB_YES?"Yes":v==CAB_NO?"No":"Unknown";
}

static void begin(const char *title,const char *alert,uint32_t color)
{
    used=0;
    spec=(hmi_popup_config_t){.title=title,.status="READ ONLY",.status_color=PURPLE,
        .alert=alert,.alert_color=color,.name_width=142};
}

static size_t related(const cab_catalog_t *catalog,const cab_record_t *v,cab_icon_t part)
{
    const char *id=part==CI_RCD?v->fid:v->breaker;
    size_t count=0;
    for(size_t i=0;i<catalog->count;i++){
        const cab_record_t *item=catalog->rows+i;
        if(cab_id_eq(id,part==CI_RCD?item->fid:item->breaker))count++;
    }
    return count;
}

/* One popup owns one live interest. The imported inventory remains immutable
 * and has no access to the controller's allow-list. */
static const cab_relay_port_t *port;
static struct {
    lv_timer_t *timer;
    hmi_popup_t *popup;
    const cab_catalog_t *catalog;
    const cab_record_t *record;
    cab_relay_state_t state;
    bool failed,waiting,target_on;
    uint32_t started;
} interest;

void cabinet_bind_relays(const cab_relay_port_t *p)
{
    port=p && p->watch && p->poll && p->submit?p:NULL;
}

bool cabinet_relay_port_bound(void){return port!=NULL;}

static void relay_closed(void)
{
    if(!interest.timer)return;
    lv_timer_delete(interest.timer);
    memset(&interest,0,sizeof interest);
    port->watch(NULL,NULL);
}

static void relay_deleted(lv_event_t *event)
{
    if(interest.popup && lv_event_get_target(event)==interest.popup->overlay)relay_closed();
}

static cab_relay_state_t poll_relay(void)
{
    const cab_record_t *r=interest.record;
    cab_relay_state_t state=port->poll(r->relay,r->address);
    if(interest.waiting){
        /* Only a fresh matching observation resolves a submitted action.
         * Keep timeouts visible even when the next poll is simply READY. */
        const bool observed=state.status==CAB_RELAY_OBSERVED && state.known && !state.cached &&
                            state.on==interest.target_on;
        if(observed || state.status==CAB_RELAY_REJECTED)interest.waiting=false;
        else if(state.status==CAB_RELAY_READY || state.status==CAB_RELAY_REFRESHING || state.status==CAB_RELAY_PENDING ||
                state.status==CAB_RELAY_WAITING || state.status==CAB_RELAY_OBSERVED){
            const bool timeout=interest.state.status==CAB_RELAY_UNCONFIRMED ||
                               lv_tick_get()-interest.started>=15000;
            state.status=timeout?CAB_RELAY_UNCONFIRMED:CAB_RELAY_PENDING;
        }
    }
    if(state.status==CAB_RELAY_OBSERVED && (!state.known || state.cached))
        state.status=CAB_RELAY_UNCONFIRMED;
    return state;
}

static void refresh_relay(void)
{
    cabinet_record_details(interest.popup,interest.catalog,interest.record,CI_RELAY,NULL,false);
}

static void relay_tick(lv_timer_t *timer)
{
    if(timer!=interest.timer)return;
    if(!hmi_popup_visible(interest.popup) || !lv_obj_is_visible(interest.popup->overlay)){
        hmi_popup_close(interest.popup);
        relay_closed();
        return;
    }
    const cab_relay_state_t old=interest.state,new_state=poll_relay();
    /* A disconnect and fresh reply can both land between two GUI ticks.
     * Even if the label and bit are unchanged, the old press is no longer valid. */
    if(old.session!=new_state.session)hmi_popup_cancel_holds(interest.popup);
    else if(old.status==new_state.status && old.known==new_state.known && old.cached==new_state.cached &&
       old.on==new_state.on && old.allow_on==new_state.allow_on && old.allow_off==new_state.allow_off)return;
    interest.state=new_state;
    refresh_relay();
}

static bool refreshing(cab_relay_state_t state,bool on)
{
    return state.status==CAB_RELAY_REFRESHING && state.known && !state.cached && state.on!=on;
}

static bool can_hold(cab_relay_state_t state,bool on)
{
    return cab_relay_can_set(state,on) || refreshing(state,on);
}

static hmi_hold_result_t check_relay_hold(unsigned index)
{
    /* Poll on the pointer event too: a short fresh window can fall entirely
     * between two redraws. A refreshing state never authorizes a submission. */
    if(!interest.timer || interest.waiting)return HMI_HOLD_CANCEL;
    const cab_relay_state_t state=poll_relay();
    if(state.session!=interest.state.session || state.cached!=interest.state.cached)return HMI_HOLD_CANCEL;
    if(refreshing(state,index==0))return HMI_HOLD_WAIT;
    return cab_relay_can_set(state,index==0)?HMI_HOLD_READY:HMI_HOLD_CANCEL;
}

static void request_relay(bool on)
{
    if(!interest.timer || interest.waiting || !hmi_popup_visible(interest.popup) ||
       !lv_obj_is_visible(interest.popup->overlay) || !can_hold(interest.state,on))return;
    const cab_record_t *r=interest.record;
    /* Require the same feedback quality the user saw while holding. */
    const uint32_t session=interest.state.session;
    const bool cached=interest.state.cached;
    interest.state=poll_relay();
    if(session==interest.state.session && cached==interest.state.cached &&
       cab_relay_target(r) && cab_relay_can_set(interest.state,on)){
        interest.failed=!port->submit(r->relay,r->address,on,session);
        interest.waiting=!interest.failed;
        interest.target_on=on;
        interest.started=lv_tick_get();
        interest.state=poll_relay();
    }
    refresh_relay();
}

static void relay_on(void){request_relay(true);}
static void relay_off(void){request_relay(false);}

static const char *relay_hint(cab_relay_state_t state)
{
    switch(state.status){
    case CAB_RELAY_PROTECTED:return "Use Water controls";
    case CAB_RELAY_UNMAPPED:return "No control mapping";
    case CAB_RELAY_DISABLED:return "Read only";
    case CAB_RELAY_ACCEPTED:return interest.target_on?"Accepted - checking ON":"Accepted - checking OFF";
    case CAB_RELAY_OFFLINE:return "Controller offline";
    case CAB_RELAY_WAITING:return "Waiting for feedback";
    case CAB_RELAY_REJECTED:return "Rejected";
    case CAB_RELAY_UNCONFIRMED:return "Unconfirmed";
    case CAB_RELAY_PENDING:
        if(!interest.waiting)return "Request pending";
        return interest.target_on?"Waiting for ON":"Waiting for OFF";
    default:
        if(!state.known && !state.cached)return "No fresh feedback";
        if(interest.failed)return "Not sent";
        if(state.status==CAB_RELAY_OBSERVED)return "Confirmed";
        return can_hold(state,!state.on)?"Hold for 2 seconds":"Read only";
    }
}

static void bind_relay(hmi_popup_t *popup,const cab_catalog_t *catalog,const cab_record_t *r,bool simulated)
{
    cab_relay_state_t state={0};
    const bool eligible=!simulated && port && cab_relay_target(r) && cab_lookup(catalog,r->id)==r;
    if(eligible && !interest.timer){
        interest.timer=lv_timer_create(relay_tick,200,NULL);
        if(interest.timer){
            if(popup->on_close!=relay_closed){
                popup->on_close=relay_closed;
                lv_obj_add_event_cb(popup->overlay,relay_deleted,LV_EVENT_DELETE,NULL);
            }
            interest.popup=popup;
            interest.catalog=catalog;
            interest.record=r;
            port->watch(r->relay,r->address);
            interest.state=poll_relay();
        }
    }
    if(eligible && interest.timer)state=interest.state;
    if(state.cached){
        spec.status=state.on?"Last reported ON":"Last reported OFF";
        spec.status_color=GOLD;
    }else if(state.known){
        spec.status=state.on?"Output ON":"Output OFF";
        spec.status_color=state.on?BLUE:WHITE;
    }else if(eligible){
        spec.status="Output unknown";
        spec.status_color=GOLD;
    }
    spec.footer_hint=simulated?"Simulation":!cab_relay_target(r)?"Check mapping":
        !interest.timer?"Control unavailable":relay_hint(state);
    spec.commands[0].caption="Hold ON";
    spec.commands[1].caption="Hold OFF";
    spec.commands[0].color=0x136b67;
    spec.commands[1].color=0x914143;
    spec.commands[0].hold_ms=spec.commands[1].hold_ms=2000;
    spec.commands[0].press=can_hold(state,true)?relay_on:NULL;
    spec.commands[1].press=can_hold(state,false)?relay_off:NULL;
    for(unsigned i=0;i<2;i++){
        spec.commands[i].hold_check=check_relay_hold;
        spec.commands[i].max_wait_ms=1500;
    }
}

void cabinet_record_details(hmi_popup_t *popup,const cab_catalog_t *catalog,
                            const cab_record_t *v,cab_icon_t part,const cab_asset_live_t *reading,
                            bool simulated)
{
    if(interest.timer && (interest.popup!=popup || interest.record!=v || interest.catalog!=catalog ||
                          part!=CI_RELAY || simulated))hmi_popup_close(interest.popup);
    char title[80],protection[122],meter[80],out[90],linked[160];
    visible_relay=part==CI_RELAY?v:NULL;
    const char *kind=part==CI_SUPPLY?"Supply":part==CI_PHASE?"Phase":part==CI_RCD?"RCD":part==CI_BREAKER?"Breaker":part==CI_METER?"Meter":
        part==CI_RELAY?"Relay":v->input?"Input":part==CI_OUTPUT?"Modbus output":"Load";
    const char *id=part==CI_SUPPLY?(v->supply?v->supply:v->voltage):part==CI_PHASE?v->phase:part==CI_RCD?v->fid:part==CI_BREAKER?v->breaker:part==CI_METER?v->meter:
        part==CI_OUTPUT?v->address:v->id;
    snprintf(title,sizeof title,"%s  %s",kind,id?id:"?");
    begin(title,v->warning?"WARNING":v->note?"NOTE":v->spare?"SPARE":
          v->address_only?"ADDRESS ONLY":reading?"SIMULATION":NULL,v->warning?RED:GOLD);
    const size_t count=id && (part==CI_RCD || part==CI_BREAKER)?related(catalog,v,part):0;
    if(count>1){
        snprintf(out,sizeof out,"%u paths",(unsigned)count);
        add(HMI_POPUP_FIELD,"Documented",out,BLUE);
        for(size_t i=0;i<catalog->count && used<HMI_POPUP_MAX_ROWS-1;i++){
            const cab_record_t *x=catalog->rows+i;
            if(!cab_id_eq(id,part==CI_RCD?x->fid:x->breaker))continue;
            add(HMI_POPUP_SECONDARY,x->relay?x->relay:x->breaker,
                part==CI_RCD?x->breaker:x->name,x->warning?RED:WHITE);
        }
        if(count>used-1)add(HMI_POPUP_NOTE,NULL,"Search the identifier to see all paths.",GOLD);
        else if(part==CI_BREAKER)add(HMI_POPUP_SECONDARY,"Rating",v->rating,WHITE);
        hmi_popup_show(popup,&spec);
        return;
    }
    add(HMI_POPUP_NOTE,NULL,v->warning,RED);
    add(HMI_POPUP_NOTE,NULL,v->note,GOLD);
    if(!id)add(HMI_POPUP_NOTE,NULL,part==CI_PHASE?"Phase not documented for this circuit.":part==CI_RCD?"RCD not documented for this circuit.":
                    "Breaker not documented for this circuit.",GOLD);
    add(HMI_POPUP_NOTE,NULL,v->name,WHITE);
    add(HMI_POPUP_FIELD,"Location",v->location,WHITE);
    if(v->address){
        snprintf(out,sizeof out,"%s%s%s",v->relay?v->relay:"",v->relay?"  /  ":"",v->address);
        add(HMI_POPUP_FIELD,v->input?"Input":"Output",out,BLUE);
    }
    if(v->phase)add(HMI_POPUP_FIELD,"Phase",v->phase,WHITE);
    if(v->voltage){
        add(HMI_POPUP_FIELD,"Supply",v->supply,BLUE);
        add(HMI_POPUP_FIELD,"Rated output",v->voltage,BLUE);
    }
    if(v->no_protection)add(HMI_POPUP_SECONDARY,"RCD / breaker","Not applicable",WHITE);
    else if(v->breaker || v->relay){
        snprintf(protection,sizeof protection,"%s  /  %s%s%s",
                 v->fid?v->fid:v->no_fid?"N/A":"?",v->breaker?v->breaker:v->no_breaker?"N/A":"?",
                 v->rating?"  /  ":"",v->rating?v->rating:"");
        add(HMI_POPUP_FIELD,"RCD / breaker",protection,WHITE);
    }
    if(v->metered || v->ups){
        snprintf(meter,sizeof meter,"%s  /  %s",answer(v->metered),answer(v->ups));
        add(HMI_POPUP_SECONDARY,"Meter / UPS",meter,WHITE);
    }
    if(v->link_count){
        linked[0]=0;
        for(size_t i=0;i<v->link_count;i++){
            size_t n=strlen(linked);
            snprintf(linked+n,sizeof linked-n,"%s%s",i?" / ":"",v->links[i]);
        }
        add(HMI_POPUP_FIELD,"Linked relays",linked,BLUE);
    }
    add(HMI_POPUP_NOTE,NULL,v->details,WHITE);
    char watts[42],volts[42];
    if(reading){
        if(cab_reading_valid(reading->power,-1e9,1e9)){
            snprintf(watts,sizeof watts,"%.1f W",reading->power.value);
            add(HMI_POPUP_FIELD,"Branch power",watts,BLUE);
        }
        if(cab_reading_valid(reading->voltage,0,2000)){
            snprintf(volts,sizeof volts,"%.1f V",reading->voltage.value);
            add(HMI_POPUP_FIELD,"Voltage",volts,WHITE);
        }
    }else if(v->metered==CAB_YES)add(HMI_POPUP_NOTE,NULL,"No live readings in this export.",GOLD);
    if(v->address_only)add(HMI_POPUP_NOTE,NULL,"Only the relay address is documented.",GOLD);
    add(HMI_POPUP_SECONDARY,"Source",v->source,0);
    if(part==CI_RELAY)bind_relay(popup,catalog,v,simulated);
    hmi_popup_show(popup,&spec);
}

void cabinet_unknown_details(hmi_popup_t *popup,const char *label,const cab_branch_t *branch)
{
    visible_relay=NULL;
    char title[48];
    snprintf(title,sizeof title,"%s  ?",label);
    begin(title,NULL,GOLD);
    add(HMI_POPUP_FIELD,label,"Not documented",GOLD);
    if(branch)add(HMI_POPUP_SECONDARY,"Path",branch->id,WHITE);
    hmi_popup_show(popup,&spec);
}

static const char *quality(cab_quality_t q)
{
    return q==CAB_STALE?"Stale":q==CAB_INVALID || q==CAB_VALID?"Invalid":
        q==CAB_UNSUPPORTED?"Unsupported":"Unavailable";
}

void cabinet_asset_details(hmi_popup_t *popup,const cab_display_data_t *data,
                           const cab_asset_t *asset,const cab_branch_t *b)
{
    visible_relay=NULL;
    const cab_inventory_t *inv=data->inventory;
    const cab_asset_t *meter=asset->type==CAB_METER?asset:NULL;
    const cab_asset_t *relay=asset->type==CAB_RELAY?asset:NULL;
    const char *state=NULL;
    char scope[140],values[4][42];
    bool ct=false,unverified=b && b->mapping!=CAB_CONFIRMED;
    if(b)for(size_t i=0;i<b->step_count;i++){
        const cab_step_t *step=b->steps+i;
        if(step->mapping==CAB_UNKNOWN || step->mapping==CAB_UNVERIFIED)unverified=true;
        if(step->type==CAB_METER && !meter){
            meter=cab_find(inv,step->id);
            state=step->mapping==CAB_ABSENT?"None installed":"Unknown";
        }
        if(step->type==CAB_RELAY && !relay)relay=cab_find(inv,step->id);
    }
    if(b)for(size_t i=0;i<b->ct_count;i++){
        if(!meter)meter=cab_find(inv,b->ct[i].meter_id);
        if(meter && cab_id_eq(meter->id,b->ct[i].meter_id)){
            ct=true;
            if(b->ct[i].mapping!=CAB_CONFIRMED)unverified=true;
        }
    }
    begin(asset->label,unverified?"UNVERIFIED":NULL,GOLD);
    if(asset->type==CAB_LOAD)add(HMI_POPUP_NOTE,NULL,asset->alias,WHITE);
    add(HMI_POPUP_NOTE,NULL,asset->location,WHITE);
    if(relay){
        const cab_asset_live_t *live=cab_live_find(data,relay->id);
        add(HMI_POPUP_FIELD,relay->label,cab_relay_known(live)?(live->relay_on?"ON":"OFF"):
            live?quality(live->relay_quality):"Unavailable",cab_relay_known(live)?BLUE:GOLD);
    }
    if(meter){
        const cab_asset_live_t *live=cab_live_find(data,meter->id);
        const cab_asset_live_t missing={0};
        if(!live)live=&missing;
        snprintf(scope,sizeof scope,"%s%s / %u paths",ct?"CT / ":"",meter->label,
            (unsigned)cab_meter_branch_count(inv,meter->id));
        add(HMI_POPUP_FIELD,"Branch meter",scope,BLUE);
        if(asset!=meter)add(HMI_POPUP_NOTE,NULL,meter->location,WHITE);
        const cab_reading_t readings[]={live->power,live->voltage,live->current,live->energy};
        const char *names[]={"Active power","Voltage","Current","Total energy"};
        const char *units[]={"W","V","A","kWh"};
        const double max[]={1e9,2000,100000,1e12};
        for(unsigned i=0;i<4;i++){
            const bool valid=cab_reading_valid(readings[i],i?0:-1e9,max[i]);
            if(valid)snprintf(values[i],sizeof values[i],"%.1f %s",readings[i].value,units[i]);
            add(HMI_POPUP_FIELD,names[i],valid?values[i]:quality(readings[i].quality),valid?WHITE:GOLD);
        }
    }else add(HMI_POPUP_FIELD,"Meter",state?state:"Unknown",WHITE);
    add(HMI_POPUP_NOTE,NULL,"A diagram cannot confirm electrical isolation.",0);
    hmi_popup_show(popup,&spec);
}
