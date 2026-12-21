#include "gateway_relay.h"
#include <stdio.h>
#include <string.h>

static bool pending(const gateway_relay_t *r)
{
    return r->state==COMM_ACTION_QUEUED || r->state==COMM_ACTION_SENT;
}

void gateway_disconnect(gateway_relay_t *r)
{
    r->subscribed=r->known=r->result_ready=false;
    gateway_button_cancel(r);
    if(pending(r))r->state=COMM_ACTION_UNKNOWN;
}

void gateway_expire(gateway_relay_t *r, uint64_t now)
{
    if(r->holding && now-r->last_touch>=1000)gateway_button_cancel(r);
    if(pending(r) && now>=r->deadline)r->state=COMM_ACTION_TIMEOUT;
}

bool gateway_observe(gateway_relay_t *r, const char *payload, size_t n, bool retained, uint64_t now)
{
    gateway_expire(r,now);
    if(!r->subscribed || (retained && (r->known || pending(r))))return false;
    if(!payload || n!=1 || (payload[0]!='0' && payload[0]!='1')){
        r->known=false;
        return false;
    }
    r->known=true;
    r->on=payload[0]=='1';
    if(!retained && r->state==COMM_ACTION_SENT && r->command==COMM_MAIN_VALVE_OFF && !r->on)
        r->state=COMM_ACTION_OBSERVED;
    return true;
}

/* The broker enforces the ACL. Also refuse uncommissioned identities here. */
bool gateway_panel_identity(const char *uri,const char *user,const char *expected)
{
    return uri && user && expected && expected[0] && !strncmp(uri,"mqtts://",8) &&
           !strcmp(user,expected);
}

/* Private development site only. The username is a local configuration
 * check. Broker ACLs and controller interlocks remain mandatory. */
bool gateway_dev_panel(const char *uri,const char *broker,const char *user,const char *expected)
{
    if(!uri || !broker || !user || !expected || !*expected || strcmp(user,expected) ||
       strncmp(broker,"mqtt://",7) || !broker[7] || strpbrk(broker+7,":/@?# +"))return false;
    const size_t n=strlen(broker);
    return !strncmp(uri,broker,n) && (!uri[n] || !strcmp(uri+n,":1883"));
}

static bool same_gesture(const gateway_relay_t *r,const gmr_water_t *w)
{
    if(r->request_only && (!r->known || r->on || !r->panel_button || !r->live_button))return false;
    return r->panel_button==(w->gateway.hmi_open_permitted==GMR_GUARD_YES) &&
           (!r->panel_button || (r->result_ready && r->live_channel==r->live_button)) &&
           (r->live_button?gmr_water_live_request(w):gmr_water_can_disarm(w));
}

/* Only the result topic of the active profile reaches this function.
 * MQTT delivers byte spans. Reject truncation, suffixes and embedded NULs. */
void gateway_receipt(gateway_relay_t *r,const char *id,const void *payload,size_t length,
                     bool retained,uint64_t now)
{
    gateway_expire(r,now);
    if(retained || !r->result_ready || !r->panel_button || r->live_channel!=r->live_button ||
       r->state!=COMM_ACTION_SENT || r->command!=COMM_MAIN_VALVE_DISARM ||
       !id || strlen(id)!=32 || !payload || length<33)return;
    const char *body=payload;
    if(memcmp(body,id,32) || body[32]!=':')return;
    const char *expected=r->live_button?"confirmed":"simulated";
    if(length==33+6 && !memcmp(body+33,"failed",6))r->state=COMM_ACTION_REJECTED;
    else if(length==33+strlen(expected) && !memcmp(body+33,expected,length-33))r->receipt=true;
}

/* Require both the matching controller receipt and fresh Water. */
void gateway_water(gateway_relay_t *r,const gmr_water_t *w,bool retained,uint64_t now)
{
    gateway_expire(r,now);
    if(r->state==COMM_ACTION_QUEUED && (!gmr_water_control_fresh(w,now) || !gmr_water_can_stop(w)))
        r->state=COMM_ACTION_REJECTED;
    if((r->holding || r->button || r->release_pending) && (!gmr_water_control_fresh(w,now) || !same_gesture(r,w)))
        gateway_button_cancel(r);
    if(!retained && r->state==COMM_ACTION_SENT && r->command==COMM_MAIN_VALVE_DISARM &&
       gmr_water_control_fresh(w,now) && w->revision!=r->sent_revision &&
       w->protection==GMR_PROTECTION_DISARMED && (!r->panel_button || r->receipt)){
        const bool live=gmr_water_can_stop(w) && w->relay==GMR_RELAY_ON && gmr_water_all_dry(w);
        const bool test=gmr_water_simulation(w) && !(r->known && r->on);
        if(r->live_button?live:test)r->state=COMM_ACTION_OBSERVED;
    }
}

static bool allowed(const gateway_relay_t *r,const gmr_water_t *w,comm_action_t cmd,uint64_t now)
{
    if(!gmr_water_control_fresh(w,now))return false;
    if(cmd==COMM_MAIN_VALVE_OFF)return !r->request_only && gmr_water_can_stop(w);
    if(cmd==COMM_MAIN_VALVE_PRESS || cmd==COMM_MAIN_VALVE_HOLD || cmd==COMM_MAIN_VALVE_DISARM)
        return same_gesture(r,w) && !(r->known && r->on);
    return false;
}

bool gateway_queue(gateway_relay_t *r,const gmr_water_t *w,comm_action_t command,uint64_t now)
{
    gateway_expire(r,now);
    if(!r->subscribed)return false;
    if(command==COMM_MAIN_VALVE_RELEASE){
        if(!r->holding)return false;
        r->holding=false;
        r->release_pending=true;
        if(!gateway_completion_queued(r))r->button=r->following=0;
        return true;
    }
    if(command==COMM_MAIN_VALVE_PRESS || command==COMM_MAIN_VALVE_OPEN_PRESS){
        if(pending(r) || r->holding || r->button || r->release_pending || !w)return false;
        r->live_button=command==COMM_MAIN_VALVE_OPEN_PRESS;
        r->panel_button=w->gateway.hmi_open_permitted==GMR_GUARD_YES;
        r->receipt=false;
        command=COMM_MAIN_VALVE_PRESS;
    }
    if(pending(r) || r->following || gateway_completion_queued(r) ||
       r->release_pending || !allowed(r,w,command,now))return false;
    if(command==COMM_MAIN_VALVE_PRESS){
        if(r->holding)return false;
        r->holding=true;
        r->started=now;
        r->state=COMM_ACTION_IDLE;
    }else if(command==COMM_MAIN_VALVE_HOLD || command==COMM_MAIN_VALVE_DISARM){
        if(!r->holding || r->state!=COMM_ACTION_IDLE || now<=r->last_touch)return false;
        if(command==COMM_MAIN_VALVE_DISARM &&
           (now-r->started<5000 || (r->panel_button && now-r->started>=5750)))return false;
    }else if(r->holding)return false;
    if(r->holding){
        if(r->button){
            if(now-r->button_time>=500)return false;
            r->following=command;
        }else{
            r->button=command;
            r->button_time=now;
        }
        r->last_touch=now;
        return true;
    }
    r->command=command;
    r->deadline=now+1500;
    r->state=COMM_ACTION_QUEUED;
    return true;
}

const char *gateway_take(gateway_relay_t *r,const gmr_water_t *w,uint64_t now)
{
    gateway_expire(r,now);
    if(!r->subscribed || r->state!=COMM_ACTION_QUEUED)return NULL;
    if(r->command!=COMM_MAIN_VALVE_OFF || !allowed(r,w,r->command,now)){r->state=COMM_ACTION_REJECTED;return NULL;}
    r->sent_revision=w->revision;
    r->deadline=now+10000;
    r->state=COMM_ACTION_SENT;
    return "0";
}

void gateway_button_cancel(gateway_relay_t *r)
{
    r->holding=r->release_pending=false;
    r->button=r->following=0;
}

/* Once a hold qualifies, only the protection controller may restore water.
 * Never send virtual button traffic to an equipment /set topic. */
bool gateway_button_take(gateway_relay_t *r,const gmr_water_t *w,uint64_t now,
                         const char *id,uint64_t utc_ms,char *frame,size_t size)
{
    gateway_expire(r,now);
    if(!r->subscribed || (!r->button && !r->release_pending))return false;
    const comm_action_t phase=r->button?r->button:COMM_MAIN_VALVE_RELEASE;
    const bool release=phase==COMM_MAIN_VALVE_RELEASE;
    const uint64_t sampled=release?now:r->button_time;
    r->button=r->following;
    r->button_time=r->last_touch;
    r->following=0;
    /* Even a release can complete a timed HA binary-sensor gesture.
     * Drop it on loss of the simulation interlock and let the sensor expire. */
    if(now-sampled>=500 || !allowed(r,w,release?COMM_MAIN_VALVE_HOLD:phase,now)){
        gateway_button_cancel(r);
        r->state=COMM_ACTION_REJECTED;
        return false;
    }
    if(release)r->release_pending=false;
    const char *name=release?"release":phase==COMM_MAIN_VALVE_PRESS?"press":
                     phase==COMM_MAIN_VALVE_HOLD?"hold":"complete";
    const int n=snprintf(frame,size,"{\"v\":1,\"id\":\"%s\",\"state\":\"%s\",\"phase\":\"%s\","
                         "\"ms\":%llu,\"ts_ms\":%llu}",id,release?"OFF":"ON",name,
                         (unsigned long long)(sampled-r->started),
                         (unsigned long long)utc_ms);
    if(n<=0 || (size_t)n>=size){
        gateway_button_cancel(r);
        r->state=COMM_ACTION_REJECTED;
        return false;
    }
    if(phase==COMM_MAIN_VALVE_DISARM){
        r->sent_revision=w->revision;
        r->deadline=now+20000;
        r->command=phase;
        r->state=COMM_ACTION_SENT;
    }
    return true;
}
