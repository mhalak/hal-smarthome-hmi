#include "gateway_relay.h"
#include <stdio.h>
#include <string.h>

static bool pending(const gateway_relay_t *r)
{
    return r->state==COMM_ACTION_QUEUED || r->state==COMM_ACTION_SENT;
}

static void cancel_hold(gateway_relay_t *r,const char *reason)
{
    if(r->holding || r->button || r->release_pending)r->hold_fault=reason;
    gateway_button_cancel(r);
}

void gateway_disconnect(gateway_relay_t *r)
{
    r->subscribed=r->known=r->result_ready=false;
    cancel_hold(r,"disconnect");
    if(pending(r))r->state=COMM_ACTION_UNKNOWN;
}

void gateway_expire(gateway_relay_t *r, uint64_t now)
{
    if(r->holding && now-r->last_touch>=1000)cancel_hold(r,"touch_timeout");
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
    if(!r->request_only && !retained && r->state==COMM_ACTION_SENT && r->command==COMM_MAIN_VALVE_OFF && !r->on)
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
    return r->result_ready && r->known && !r->on && gmr_water_live_request(w);
}

/* Only the result topic of the active profile reaches this function.
 * MQTT delivers byte spans. Reject truncation, suffixes and embedded NULs. */
void gateway_receipt(gateway_relay_t *r,const char *id,const void *payload,size_t length,
                     bool retained,uint64_t now)
{
    gateway_expire(r,now);
    if(retained || !r->result_ready ||
       r->state!=COMM_ACTION_SENT || (!r->request_only && r->command!=COMM_MAIN_VALVE_DISARM) ||
       !id || strlen(id)!=32 || !payload || length<33)return;
    const char *body=payload;
    if(memcmp(body,id,32) || body[32]!=':')return;
    const char *expected="confirmed";
    if(length==33+6 && !memcmp(body+33,"failed",6))r->state=COMM_ACTION_REJECTED;
    else if(length==33+strlen(expected) && !memcmp(body+33,expected,length-33))r->receipt=true;
}

static bool allowed(const gateway_relay_t *,const gmr_water_t *,comm_action_t,uint64_t);

/* Require both the matching controller receipt and fresh Water. */
void gateway_water(gateway_relay_t *r,const gmr_water_t *w,bool retained,uint64_t now)
{
    gateway_expire(r,now);
    if(r->state==COMM_ACTION_QUEUED && !allowed(r,w,r->command,now))
        r->state=COMM_ACTION_REJECTED;
    if((r->holding || r->button || r->release_pending) && (!gmr_water_control_fresh(w,now) || !same_gesture(r,w)))
        cancel_hold(r,gmr_water_control_fresh(w,now)?"guard_changed":"water_stale");
    if(!retained && r->state==COMM_ACTION_SENT && (r->request_only || r->command==COMM_MAIN_VALVE_DISARM) &&
       gmr_water_control_fresh(w,now) && w->revision!=r->sent_revision &&
       w->protection==GMR_PROTECTION_DISARMED && r->receipt){
        const bool live=r->command==COMM_MAIN_VALVE_OFF?
            gmr_water_gateway_idle(w) && w->relay==GMR_RELAY_OFF && w->gateway.locked==GMR_GUARD_YES:
            gmr_water_can_stop(w) && w->relay==GMR_RELAY_ON && gmr_water_all_dry(w);
        if(live)r->state=COMM_ACTION_OBSERVED;
    }
}

static bool allowed(const gateway_relay_t *r,const gmr_water_t *w,comm_action_t cmd,uint64_t now)
{
    if(!gmr_water_control_fresh(w,now))return false;
    if(r->request_only && (cmd==COMM_MAIN_VALVE_ON || cmd==COMM_MAIN_VALVE_OFF)){
        if(!r->result_ready || !r->known)return false;
        return cmd==COMM_MAIN_VALVE_ON?!r->on && gmr_water_manual_on(w):
               r->on && w->relay==GMR_RELAY_ON && gmr_water_can_stop(w);
    }
    if(cmd==COMM_MAIN_VALVE_OFF)return gmr_water_can_stop(w);
    if(cmd==COMM_MAIN_VALVE_OPEN_PRESS || cmd==COMM_MAIN_VALVE_HOLD || cmd==COMM_MAIN_VALVE_DISARM)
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
    if(pending(r) || r->following || gateway_completion_queued(r) ||
       r->release_pending || !allowed(r,w,command,now))return false;
    if(command==COMM_MAIN_VALVE_OPEN_PRESS){
        if(r->holding || r->button)return false;
        r->receipt=false;
        r->holding=true;
        r->started=now;
        r->hold_fault=NULL;
        r->state=COMM_ACTION_IDLE;
    }else if(command==COMM_MAIN_VALVE_HOLD || command==COMM_MAIN_VALVE_DISARM){
        if(!r->holding || r->state!=COMM_ACTION_IDLE || now<=r->last_touch)return false;
        if(command==COMM_MAIN_VALVE_DISARM &&
           (now-r->started<5000 || now-r->started>=5750))return false;
    }else if(r->holding || r->button)return false;
    r->receipt=false;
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
    r->queued_manual_session=w->manual_session;
    r->command=command;
    r->deadline=now+(r->request_only?500:1500);
    r->state=COMM_ACTION_QUEUED;
    return true;
}

const char *gateway_take(gateway_relay_t *r,const gmr_water_t *w,uint64_t now)
{
    gateway_expire(r,now);
    if(r->request_only || !r->subscribed || r->state!=COMM_ACTION_QUEUED)return NULL;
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

bool gateway_manual_frame(comm_action_t command,bool release,const char *id,
                          uint64_t utc_ms,char *frame,size_t size)
{
    if(!id || strlen(id)!=32 || (command!=COMM_MAIN_VALVE_ON && command!=COMM_MAIN_VALVE_OFF))return false;
    const bool on=command==COMM_MAIN_VALVE_ON;
    const int n=snprintf(frame,size,"{\"v\":1,\"id\":\"%s\",\"state\":\"%s\",\"phase\":\"manual_%s\","
                         "\"ms\":0,\"ts_ms\":%llu}",id,on?"ON":"OFF",release?"release":on?"on":"off",
                         (unsigned long long)utc_ms);
    return n>0 && (size_t)n<size;
}

/* Once a hold qualifies, only the protection controller may restore water.
 * Never send virtual button traffic to an equipment /set topic. */
bool gateway_button_take(gateway_relay_t *r,const gmr_water_t *w,uint64_t now,
                         const char *id,uint64_t utc_ms,char *frame,size_t size)
{
    gateway_expire(r,now);
    if(r->request_only && r->subscribed && r->state==COMM_ACTION_QUEUED){
        r->state=COMM_ACTION_REJECTED;
        if(r->queued_manual_session!=w->manual_session || !allowed(r,w,r->command,now))return false;
        if(!gateway_manual_frame(r->command,false,id,utc_ms,frame,size))return false;
        r->sent_revision=w->revision;
        r->deadline=now+20000;
        r->state=COMM_ACTION_SENT;
        return true;
    }
    if(!r->subscribed || (!r->button && !r->release_pending))return false;
    const comm_action_t phase=r->button?r->button:COMM_MAIN_VALVE_RELEASE;
    const bool release=phase==COMM_MAIN_VALVE_RELEASE;
    const uint64_t sampled=release?now:r->button_time;
    r->button=r->following;
    r->button_time=r->last_touch;
    r->following=0;
    /* The controller requires a matching release after completion. */
    if(now-sampled>=500 || !allowed(r,w,release?COMM_MAIN_VALVE_HOLD:phase,now)){
        r->hold_fault=now-sampled>=500?"queue_stale":
                      gmr_water_control_fresh(w,now)?"guard_changed":"water_stale";
        gateway_button_cancel(r);
        r->state=COMM_ACTION_REJECTED;
        return false;
    }
    if(release)r->release_pending=false;
    const char *name=release?"release":phase==COMM_MAIN_VALVE_OPEN_PRESS?"press":
                     phase==COMM_MAIN_VALVE_HOLD?"hold":"complete";
    const int n=snprintf(frame,size,"{\"v\":1,\"id\":\"%s\",\"state\":\"%s\",\"phase\":\"%s\","
                         "\"ms\":%llu,\"ts_ms\":%llu}",id,release?"OFF":"ON",name,
                         (unsigned long long)(sampled-r->started),
                         (unsigned long long)utc_ms);
    if(n<=0 || (size_t)n>=size){
        r->hold_fault="frame_size";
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
