#include "ha_action.h"
#include <stdio.h>
#include <string.h>

bool ha_action_topics(ha_action_t *a,const char *panel)
{
    a->request_topic[0]=a->result_topic[0]=0;
    if(!panel || !*panel || strlen(panel)>32 ||
       panel[strspn(panel,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")])
        return false;
    snprintf(a->request_topic,sizeof a->request_topic,"hmi/%s/actions/v1/request",panel);
    snprintf(a->result_topic,sizeof a->result_topic,"hmi/%s/actions/v1/result",panel);
    return true;
}

void ha_action_disconnect(ha_action_t *a)
{
    a->subscribed=false;
    if(a->state==COMM_ACTION_QUEUED)a->state=COMM_ACTION_REJECTED;
    if(a->state==COMM_ACTION_SENT)a->state=COMM_ACTION_UNKNOWN;
}

static void expire(ha_action_t *a,uint64_t now)
{
    const uint64_t elapsed=now-a->started;
    if(a->state==COMM_ACTION_QUEUED && elapsed>=1000)a->state=COMM_ACTION_REJECTED;
    if(a->state==COMM_ACTION_SENT && elapsed>=60000)a->state=COMM_ACTION_TIMEOUT;
    /* Never automatically retry a write with an uncertain outcome. */
    if(elapsed>=((a->slot==4 && a->state==COMM_ACTION_ACCEPTED)?15000u:300000u))a->state=COMM_ACTION_IDLE;
}

static const char *const actions[]={
    "softener.start_regeneration","filter1.replace","filter2.replace","filter3.replace","softener.salt20"
};

static bool idle(const gmr_water_t *w,uint64_t now,unsigned slot)
{
    if(slot)return slot<=4 && gmr_water_control_fresh(w,now) && (slot==4 || (w->valid&GMR_WATER_TOTAL));
    return gmr_water_control_fresh(w,now) && gmr_water_all_dry(w) &&
           w->relay==GMR_RELAY_ON && w->position!=GMR_VALVE_CLOSED &&
           (w->softener.status==GMR_SOFT_ONLINE || w->softener.status==GMR_SOFT_HOLIDAY) &&
           w->softener.enabled==GMR_SOFT_OFF &&
           (w->softener.valid&GMR_SOFT_PROGRESS) && w->softener.regen_pct==0;
}

bool ha_action_ready(ha_action_t *a,const gmr_water_t *w,uint64_t now)
{
    expire(a,now);
    return a->subscribed && (a->state==COMM_ACTION_IDLE || a->state==COMM_ACTION_REJECTED)
           && idle(w,now,a->slot);
}

bool ha_action_queue(ha_action_t *a,const gmr_water_t *w,uint64_t now,uint64_t utc,const char id[33])
{
    if(!ha_action_ready(a,w,now) || utc<1000000000000ULL || utc>9999999999999ULL)return false;
    memcpy(a->id,id,sizeof a->id);
    a->started=now;
    a->utc_ms=utc;
    a->state=COMM_ACTION_QUEUED;
    return true;
}

bool ha_action_take(ha_action_t *a,const gmr_water_t *w,uint64_t now,char *frame,size_t cap)
{
    expire(a,now);
    if(a->state!=COMM_ACTION_QUEUED)return false;
    a->state=COMM_ACTION_REJECTED;
    if(!a->subscribed || !idle(w,now,a->slot))return false;
    int n=snprintf(frame,cap,"{\"v\":1,\"id\":\"%s\",\"action\":\"%s\",\"ts_ms\":%llu}",
                   a->id,actions[a->slot],(unsigned long long)a->utc_ms);
    if(n<=0 || (size_t)n>=cap)return false;
    a->state=COMM_ACTION_SENT;
    return true;
}

void ha_action_result(ha_action_t *a,const char *p,size_t n,bool retained,uint64_t now)
{
    expire(a,now);
    if(retained || !a->subscribed || a->state!=COMM_ACTION_SENT || n<=32 || memcmp(p,a->id,32))return;
    if(a->slot && n==41 && !memcmp(p+32,":recorded",9))a->state=COMM_ACTION_ACCEPTED;
    else if(!a->slot && n==42 && !memcmp(p+32,":requested",10))a->state=COMM_ACTION_ACCEPTED;
    else if(n==41 && !memcmp(p+32,":rejected",9))a->state=COMM_ACTION_REJECTED;
    else if(n==40 && !memcmp(p+32,":unknown",8))a->state=COMM_ACTION_UNKNOWN;
}

/* Fixed frames never carry a service target, notes or free-form strings to LVGL. */
bool ha_log_read(ha_log_t *log,const char *p,size_t n,bool retained,uint64_t now)
{
    if(retained || n<8 || n>98 || (n-8)%15 || memcmp(p,"WM1:",4))return false;
    ha_log_t next={.received=now,.valid=true};
    for(unsigned i=0;i<4;i++){
        if(p[4+i]=='1')next.mask|=1u<<i;
        else if(p[4+i]!='0')return false;
    }
    for(size_t offset=8;offset<n;offset+=15){
        const char *r=p+offset+1;
        if(r[-1]!=':')return false;
        if(r[0]=='S'){
            if(r[1]!='+')return false;
        }else if(r[0]<'1'||r[0]>'3'||(r[1]!='I'&&r[1]!='R'))return false;
        for(int i=2;i<14;i++)if(r[i]<'0'||r[i]>'9')return false;
        if(memcmp(r+6,"01",2)<0 || memcmp(r+6,"12",2)>0 ||
           memcmp(r+8,"01",2)<0 || memcmp(r+8,"31",2)>0 ||
           memcmp(r+10,"23",2)>0 || r[12]>'5')return false;
        memcpy(next.rows[next.count++],r,14);
    }
    *log=next;
    return true;
}

bool ha_log_fresh(const ha_log_t *log,uint64_t now)
{
    return log->valid && now>=log->received && now-log->received<45000;
}
