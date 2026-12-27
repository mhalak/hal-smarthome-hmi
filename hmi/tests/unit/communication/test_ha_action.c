#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ha_action.h"

int main(int argc,char **argv)
{
    assert(argc==3);
    ha_action_t a={0};
    gmr_water_t w={.state=GMR_WATER_LIVE,.received_ms=10,.leak=GMR_WATER_DRY,
        .group_leak=GMR_WATER_DRY,.relay=GMR_RELAY_ON,.softener={
        .status=GMR_SOFT_ONLINE,.enabled=GMR_SOFT_OFF,.valid=GMR_SOFT_PROGRESS}};
    const char id[]="0123456789abcdef0123456789abcdef";
    const uint64_t utc=1800000000000ULL;
    char frame[160];
    assert(!ha_action_topics(&a,"other/#"));
    assert(ha_action_topics(&a,argv[1]));
    ha_log_t log={0};
    const char snapshot[]="WM1:1111:1R202612241230:S+202612221405";
    assert(!ha_log_read(&log,snapshot,strlen(snapshot),true,100));
    assert(!ha_log_read(&log,snapshot,strlen(snapshot)-1,false,100));
    assert(!ha_log_read(&log,"WM1:1102",8,false,100));
    assert(!ha_log_read(&log,"WM1:1111:1R202613011230",23,false,100));
    assert(ha_log_read(&log,snapshot,strlen(snapshot),false,100));
    assert(log.count==2 && log.mask==15 && !strcmp(log.rows[1],"S+202612221405"));
    assert(ha_log_fresh(&log,100) && !ha_log_fresh(&log,45100));
    assert(!ha_log_read(&log,"WM1:1111:9R202612241230",23,false,200));
    assert(log.received==100 && log.count==2);
    for(unsigned slot=1;slot<=4;slot++){
        ha_action_t m={.slot=slot,.subscribed=true};
        w.valid=GMR_WATER_TOTAL;
        assert(ha_action_queue(&m,&w,20,utc,id));
        assert(ha_action_take(&m,&w,21,frame,sizeof frame));
        puts(frame);
        assert(!ha_action_take(&m,&w,22,frame,sizeof frame));
        ha_action_result(&m,argv[2],strlen(argv[2]),false,23);
        assert(m.state==COMM_ACTION_SENT);
        ha_action_result(&m,"0123456789abcdef0123456789abcdef:recorded",41,false,23);
        assert(m.state==COMM_ACTION_ACCEPTED);
        assert(!ha_action_ready(&m,&w,24));
    }
    ha_action_t f={.slot=2,.subscribed=true};
    w.valid=0;
    assert(!ha_action_queue(&f,&w,20,utc,id));
    w.valid=GMR_WATER_TOTAL;
    assert(ha_action_queue(&f,&w,20,utc,id));
    w.valid=0;
    assert(!ha_action_take(&f,&w,21,frame,sizeof frame));
    assert(!ha_action_ready(&(ha_action_t){.slot=5,.subscribed=true},&w,20));
    puts(a.request_topic);
    puts(a.result_topic);
    assert(!ha_action_queue(&a,&w,10,utc,id));
    a.subscribed=true;
    assert(!ha_action_queue(&a,&w,10,0,id));
    assert(!ha_action_queue(&a,&w,15010,utc,id));
    w.softener.valid=0;
    assert(!ha_action_ready(&a,&w,10));
    w.softener.valid=GMR_SOFT_PROGRESS;
    w.softener.regen_pct=1;
    assert(!ha_action_ready(&a,&w,10));
    w.softener.regen_pct=0;
    w.softener.enabled=GMR_SOFT_UNKNOWN;
    assert(!ha_action_ready(&a,&w,10));
    w.softener.enabled=GMR_SOFT_OFF;
    w.softener.status=GMR_SOFT_OFFLINE;
    assert(!ha_action_ready(&a,&w,10));
    w.softener.status=GMR_SOFT_HOLIDAY;
    assert(ha_action_ready(&a,&w,10));
    w.state=GMR_WATER_HELD;
    assert(!ha_action_ready(&a,&w,10));
    w.state=GMR_WATER_LIVE;
    w.group_leak=GMR_WATER_UNKNOWN;
    assert(!ha_action_ready(&a,&w,10));
    w.group_leak=GMR_WATER_DRY;
    w.position=GMR_VALVE_CLOSED;
    assert(!ha_action_ready(&a,&w,10));
    w.position=GMR_VALVE_OPEN;
    w.relay=GMR_RELAY_OFF;
    assert(!ha_action_ready(&a,&w,10));
    w.relay=GMR_RELAY_ON;
    assert(ha_action_queue(&a,&w,10,utc,id));
    w.leak=GMR_WATER_WET;
    assert(!ha_action_take(&a,&w,11,frame,sizeof frame));
    w.leak=GMR_WATER_DRY;
    assert(ha_action_queue(&a,&w,12,utc,id));
    assert(!ha_action_queue(&a,&w,12,utc,id));
    assert(ha_action_take(&a,&w,13,frame,sizeof frame));
    puts(frame);
    assert(!ha_action_take(&a,&w,14,frame,sizeof frame));
    size_t n=strlen(argv[2]);
    ha_action_result(&a,argv[2],n,true,15);
    ha_action_result(&a,argv[2]+1,n-1,false,15);
    ha_action_result(&a,"1123456789abcdef0123456789abcdef:requested",n,false,15);
    assert(a.state==COMM_ACTION_SENT);
    ha_action_result(&a,argv[2],n,false,16);
    assert(a.state==COMM_ACTION_ACCEPTED);
    assert(!ha_action_ready(&a,&w,17));
    w.received_ms=301000;
    assert(ha_action_ready(&a,&w,301000));
    assert(ha_action_queue(&a,&w,301000,utc,id));
    ha_action_disconnect(&a);
    assert(!ha_action_take(&a,&w,301001,frame,sizeof frame));
    a.subscribed=true;
    assert(ha_action_queue(&a,&w,301002,utc,id));
    assert(ha_action_take(&a,&w,301003,frame,sizeof frame));
    ha_action_result(&a,argv[2],n,false,361004);
    assert(a.state==COMM_ACTION_TIMEOUT);
    w.received_ms=610000;
    assert(ha_action_queue(&a,&w,610000,utc,id));
    assert(!ha_action_take(&a,&w,611000,frame,sizeof frame));
    assert(ha_action_queue(&a,&w,611001,utc,id));
    assert(ha_action_take(&a,&w,611002,frame,sizeof frame));
    ha_action_result(&a,"0123456789abcdef0123456789abcdef:rejected",41,false,611003);
    assert(a.state==COMM_ACTION_REJECTED);
    assert(ha_action_queue(&a,&w,611004,utc,id));
    assert(ha_action_take(&a,&w,611005,frame,sizeof frame));
    ha_action_result(&a,"0123456789abcdef0123456789abcdef:unknown",40,false,611006);
    assert(a.state==COMM_ACTION_UNKNOWN && !ha_action_ready(&a,&w,611007));
    w.received_ms=920000;
    assert(ha_action_queue(&a,&w,920000,utc,id));
    assert(ha_action_take(&a,&w,920001,frame,sizeof frame));
    ha_action_disconnect(&a);
    a.subscribed=true;
    assert(a.state==COMM_ACTION_UNKNOWN && !ha_action_ready(&a,&w,920002));
    assert(!ha_action_take(&a,&w,920003,frame,sizeof frame));
    return 0;
}
