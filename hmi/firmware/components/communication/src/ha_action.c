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
    if(elapsed>=300000)a->state=COMM_ACTION_IDLE;
}

static bool idle(const gmr_water_t *w,uint64_t now)
{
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
           && idle(w,now);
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
    if(!a->subscribed || !idle(w,now))return false;
    int n=snprintf(frame,cap,"{\"v\":1,\"id\":\"%s\",\"action\":\"softener.start_regeneration\",\"ts_ms\":%llu}",
                   a->id,(unsigned long long)a->utc_ms);
    if(n<=0 || (size_t)n>=cap)return false;
    a->state=COMM_ACTION_SENT;
    return true;
}

void ha_action_result(ha_action_t *a,const char *p,size_t n,bool retained,uint64_t now)
{
    expire(a,now);
    if(retained || !a->subscribed || a->state!=COMM_ACTION_SENT || n<=32 || memcmp(p,a->id,32))return;
    if(n==42 && !memcmp(p+32,":requested",10))a->state=COMM_ACTION_ACCEPTED;
    else if(n==41 && !memcmp(p+32,":rejected",9))a->state=COMM_ACTION_REJECTED;
    else if(n==40 && !memcmp(p+32,":unknown",8))a->state=COMM_ACTION_UNKNOWN;
}
