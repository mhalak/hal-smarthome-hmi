#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gateway_relay.h"
static void ready(gmr_water_t *w,bool armed)
{
    w->gateway.ready=GMR_GUARD_YES;
    w->gateway.locked=w->gateway.open_permitted=w->gateway.hmi_open_permitted=armed?GMR_GUARD_YES:GMR_GUARD_NO;
    w->gateway.lock_pending=w->gateway.open_pending=GMR_GUARD_NO;
}

/* Reproduce a press while the MQTT task is inside its read poll. The first
 * hold can arrive before the dispatcher consumes the press. No hardware. */
static void delayed_dispatch(void)
{
    const char *id="11223344556677889900112233445566";
    gateway_relay_t r={.subscribed=true,.known=true,.result_ready=true};
    gmr_water_t w={.state=GMR_WATER_LIVE,.relay=GMR_RELAY_OFF,.valid=GMR_WATER_FLOW,
        .leak=GMR_WATER_DRY,.group_leak=GMR_WATER_DRY,.protection=GMR_PROTECTION_ARMED};
    ready(&w,true);
    char frame[192];
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,1000));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,1250));
    assert(gateway_button_take(&r,&w,1320,id,50000,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"press\"") && strstr(frame,"\"ms\":0,"));
    assert(gateway_button_take(&r,&w,1321,id,50001,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"hold\"") && strstr(frame,"\"ms\":250,"));
    for(unsigned t=1500;t<=5750;t+=250){
        assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,t));
        if(t!=5750)assert(gateway_button_take(&r,&w,t+50,id,50000+t,frame,sizeof frame));
    }
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,6000));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,6001));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,6002));
    assert(gateway_button_take(&r,&w,6020,id,56020,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"hold\"") && strstr(frame,"\"ms\":4750,"));
    assert(gateway_button_take(&r,&w,6021,id,56021,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"complete\"") && strstr(frame,"\"ms\":5000,"));
    assert(gateway_button_take(&r,&w,6022,id,56022,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"release\""));
    assert(!gateway_button_take(&r,&w,6023,id,56023,frame,sizeof frame));
    assert(r.state==COMM_ACTION_SENT && !gateway_take(&r,&w,6023));

    gateway_disconnect(&r);
    r.subscribed=r.known=r.result_ready=true;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,7000));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,7250));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,7260));
    assert(gateway_button_take(&r,&w,7300,id,57000,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"release\""));
    assert(!gateway_button_take(&r,&w,7301,id,57001,frame,sizeof frame));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,7500));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,7750));
    assert(!gateway_button_take(&r,&w,8000,id,58000,frame,sizeof frame)); /* stale press */
    assert(r.hold_fault && !strcmp(r.hold_fault,"queue_stale"));
    assert(!gateway_button_take(&r,&w,8001,id,58001,frame,sizeof frame));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,8500));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,8750));
    assert(!r.hold_fault);
    w.group_leak=GMR_WATER_WET;
    assert(!gateway_button_take(&r,&w,8800,id,58800,frame,sizeof frame));
    w.group_leak=GMR_WATER_DRY;
    assert(r.hold_fault && !strcmp(r.hold_fault,"guard_changed"));
    assert(!gateway_button_take(&r,&w,8801,id,58801,frame,sizeof frame));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,9000));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,9250));
    gateway_disconnect(&r);
    r.subscribed=true;
    assert(!gateway_button_take(&r,&w,9300,id,59300,frame,sizeof frame));
    assert(r.hold_fault && !strcmp(r.hold_fault,"disconnect"));
    r.known=r.result_ready=true;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,10000));
    gateway_expire(&r,10999);
    assert(r.holding && !r.hold_fault);
    gateway_expire(&r,11000);
    assert(!r.holding && r.hold_fault && !strcmp(r.hold_fault,"touch_timeout"));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,12000));
    w.state=GMR_WATER_INVALID;
    gateway_water(&r,&w,false,12005);
    assert(!r.holding && r.hold_fault && !strcmp(r.hold_fault,"water_stale"));
    w.state=GMR_WATER_LIVE;
    w.received_ms=15500;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,15500));
    w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    gateway_water(&r,&w,false,15505);
    assert(!r.holding && r.hold_fault && !strcmp(r.hold_fault,"guard_changed"));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,20750));
}

static void panel_request(void)
{
    gateway_relay_t r={.subscribed=true,.known=true,.request_only=true};
    gmr_water_t w={.state=GMR_WATER_LIVE,.relay=GMR_RELAY_OFF,.valid=GMR_WATER_FLOW,
        .leak=GMR_WATER_DRY,.group_leak=GMR_WATER_DRY,.protection=GMR_PROTECTION_ARMED};
    ready(&w,false);
    w.gateway.locked=w.gateway.open_permitted=GMR_GUARD_YES;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,100));
    w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,101)); /* result SUBACK */
    r.result_ready=true;
    r.known=false;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,101));
    r.known=true;
    w.flow_lpm=1;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,101));
    w.flow_lpm=0;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,15000));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,103));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,110));
    w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    gateway_water(&r,&w,false,115);
    w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    assert(!r.holding && !r.button);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,120));
    w.gateway.open_permitted=GMR_GUARD_NO;
    gateway_water(&r,&w,false,122);
    assert(!r.holding);
    w.gateway.open_permitted=GMR_GUARD_YES;
    char frame[192];
    puts(PANEL_LIVE_REQUEST);
    puts(PANEL_LIVE_RESULT);
    for(unsigned t=0;t<=5250;t+=250){
        const comm_action_t cmd=t==0?COMM_MAIN_VALVE_OPEN_PRESS:t==5250?COMM_MAIN_VALVE_DISARM:COMM_MAIN_VALVE_HOLD;
        if(t==5000)continue;
        assert(gateway_queue(&r,&w,cmd,200+t));
        assert(gateway_button_take(&r,&w,200+t,"11223344556677889900112233445566",1800000000000ULL+t,frame,sizeof frame));
        assert(!gateway_take(&r,&w,200+t));
        puts(frame);
    }
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,5451));
    assert(gateway_button_take(&r,&w,5451,"11223344556677889900112233445566",1800000005251ULL,frame,sizeof frame));
    puts(frame);
    assert(r.state==COMM_ACTION_SENT);
    w.protection=GMR_PROTECTION_DISARMED;
    w.gateway.locked=w.gateway.open_permitted=w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    w.relay=GMR_RELAY_ON;
    w.revision++;
    gateway_water(&r,&w,false,6000);
    assert(r.state==COMM_ACTION_SENT); /* Water alone cannot acknowledge */
    const char *id="11223344556677889900112233445566";
    const char *ok="11223344556677889900112233445566:confirmed";
    const char *wrong="11223344556677889900112233445567:confirmed";
    gateway_receipt(&r,id,ok,strlen(ok),true,6001);
    gateway_receipt(&r,id,ok,strlen(ok)-1,false,6001);
    gateway_receipt(&r,id,wrong,strlen(wrong),false,6001);
    gateway_receipt(&r,id,"11223344556677889900112233445566:unrelated",42,false,6001);
    gateway_receipt(&r,id,ok,strlen(ok)+1,false,6001);
    assert(!r.receipt);
    gateway_receipt(&r,id,ok,strlen(ok),false,6001);
    assert(r.receipt);
    assert(r.state==COMM_ACTION_SENT);
    w.revision++;
    gateway_water(&r,&w,true,6100);
    assert(r.state==COMM_ACTION_SENT);
    gateway_water(&r,&w,false,6200);
    assert(r.state==COMM_ACTION_OBSERVED);
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,6300));
    w.protection=GMR_PROTECTION_ARMED;
    w.gateway.locked=GMR_GUARD_YES;
    w.relay=GMR_RELAY_OFF;
    assert(!gmr_water_live_request(&w));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,6400));
    gateway_disconnect(&r);
    assert(!r.result_ready);
}

static void manual_requests(void)
{
    const char *id="11223344556677889900112233445566";
    gateway_relay_t r={.subscribed=true,.known=true,.on=true,.request_only=true,.result_ready=true};
    gmr_water_t w={.state=GMR_WATER_LIVE,.relay=GMR_RELAY_ON,.valid=GMR_WATER_FLOW,
        .leak=GMR_WATER_DRY,.group_leak=GMR_WATER_DRY,.protection=GMR_PROTECTION_DISARMED};
    ready(&w,false);
    char frame[192];
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,100));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,100));
    assert(gateway_button_take(&r,&w,110,id,50000,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"manual_off\""));
    assert(!gateway_take(&r,&w,111));
    assert(gateway_observe(&r,"0",1,false,112) && r.state==COMM_ACTION_SENT);
    w.gateway.locked=w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    w.relay=GMR_RELAY_OFF;
    w.revision++;
    gateway_water(&r,&w,false,113);
    assert(r.state==COMM_ACTION_SENT);
    gateway_receipt(&r,id,"11223344556677889900112233445566:confirmed",42,false,114);
    gateway_water(&r,&w,false,115);
    assert(r.state==COMM_ACTION_OBSERVED);
    w.leak=GMR_WATER_WET;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,120));
    w.leak=GMR_WATER_DRY;
    w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,120));
    w.gateway.hmi_open_permitted=GMR_GUARD_YES;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,120));
    w.protection=GMR_PROTECTION_ARMED;
    assert(!gateway_button_take(&r,&w,121,id,50001,frame,sizeof frame));
    assert(r.state==COMM_ACTION_REJECTED);
    w.protection=GMR_PROTECTION_DISARMED;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,122));
    assert(gateway_button_take(&r,&w,124,id,50003,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"manual_on\""));
    assert(!gateway_take(&r,&w,127));
    assert(gateway_manual_frame(r.command,true,id,50003,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"manual_release\"") && strstr(frame,"\"state\":\"ON\""));
    assert(!gateway_manual_frame(COMM_MAIN_VALVE_DISARM,true,id,50003,frame,sizeof frame));
}

int main(void)
{
    manual_requests();
    assert(gateway_dev_panel("mqtt://host","mqtt://host","screen","screen"));
    assert(gateway_dev_panel("mqtt://host:1883","mqtt://host","screen","screen"));
    assert(!gateway_dev_panel("mqtt://other","mqtt://host","screen","screen"));
    assert(!gateway_dev_panel("mqtt://host:18830","mqtt://host","screen","screen"));
    assert(!gateway_dev_panel("mqtt://host","mqtt://host","shared","screen"));
    assert(!gateway_dev_panel("mqtt://host","mqtt://host","",""));
    assert(!gateway_dev_panel("mqtts://host","mqtts://host","screen","screen"));
    assert(!gateway_dev_panel("mqtt://host:1884","mqtt://host:1884","screen","screen"));
    assert(gateway_panel_identity("mqtts://host","screen","screen"));
    assert(!gateway_panel_identity("mqtt://host","screen","screen"));
    assert(!gateway_panel_identity("mqtts://host","shared","screen"));
    assert(!gateway_panel_identity("mqtts://host","",""));
    panel_request();
    delayed_dispatch();
    gateway_relay_t r={0};
    gmr_water_t w={.state=GMR_WATER_LIVE,.relay=GMR_RELAY_OFF,.valid=GMR_WATER_FLOW,
        .leak=GMR_WATER_DRY,.group_leak=GMR_WATER_DRY,.protection=GMR_PROTECTION_DISARMED};
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,100));
    assert(!gateway_observe(&r,"1",1,true,100));
    r.subscribed=true;
    assert(!gateway_observe(&r,"toggle",6,false,100));
    assert(!gateway_observe(&r,"1x",2,false,100));
    assert(gateway_observe(&r,"0",1,true,100));
    assert(r.known && !r.on);
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,100)); /* old publisher */
    ready(&w,false);
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,100));
    w.gateway.open_permitted=GMR_GUARD_YES;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,100));
    r.command=COMM_MAIN_VALVE_ON;
    r.state=COMM_ACTION_QUEUED;
    r.deadline=1000;
    assert(!gateway_take(&r,&w,101) && r.state==COMM_ACTION_REJECTED);
    w.gateway.open_permitted=GMR_GUARD_NO;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,102));
    w.gateway.lock_pending=GMR_GUARD_YES;
    assert(!gateway_take(&r,&w,103) && r.state==COMM_ACTION_REJECTED);
    w.gateway.lock_pending=GMR_GUARD_NO;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,104));
    w.gateway.ready=GMR_GUARD_UNKNOWN;
    gateway_water(&r,&w,false,104);
    w.gateway.ready=GMR_GUARD_YES;
    assert(!gateway_take(&r,&w,104) && r.state==COMM_ACTION_REJECTED);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,104));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,105));
    assert(!strcmp(gateway_take(&r,&w,120),"0"));
    assert(!gateway_take(&r,&w,121));
    assert(!gateway_observe(&r,"0",1,true,130));
    assert(r.state==COMM_ACTION_SENT);
    assert(gateway_observe(&r,"1",1,false,135));
    assert(r.state==COMM_ACTION_SENT);
    assert(gateway_observe(&r,"0",1,false,140));
    assert(r.state==COMM_ACTION_OBSERVED);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,200));
    assert(!strcmp(gateway_take(&r,&w,300),"0"));
    gateway_expire(&r,11000);
    assert(r.state==COMM_ACTION_TIMEOUT);
    assert(gateway_observe(&r,"0",1,false,11100));
    assert(r.state==COMM_ACTION_TIMEOUT);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,12000));
    gateway_disconnect(&r);
    assert(!r.known && !r.subscribed && r.state==COMM_ACTION_UNKNOWN);
    assert(!gateway_take(&r,&w,12100));
    r.subscribed=true;
    assert(gateway_observe(&r,"0",1,true,12300));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,13000));
    assert(!gateway_take(&r,&w,15500));
    w.received_ms=16000;
    assert(r.state==COMM_ACTION_TIMEOUT);
    assert(!gateway_observe(&r,"?",1,false,17000) && !r.known);
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,17100));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,17200));
    assert(!strcmp(gateway_take(&r,&w,17300),"0"));
    gateway_disconnect(&r);
    assert(r.state==COMM_ACTION_UNKNOWN);
    r.subscribed=true;
    assert(gateway_observe(&r,"0",1,true,18000));
    w.protection=GMR_PROTECTION_UNKNOWN;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,18001));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,18001));
    w.protection=GMR_PROTECTION_ARMED;
    w.gateway.locked=GMR_GUARD_YES;
    w.gateway.open_permitted=GMR_GUARD_YES;
    assert(gmr_water_physical_ready(&w));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,18001));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,18001));
    w.gateway.open_pending=GMR_GUARD_UNKNOWN;
    assert(!gmr_water_physical_ready(&w));
    ready(&w,true);
    r.result_ready=true;
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,18001));
    w.gateway.hmi_open_permitted=GMR_GUARD_NO;
    char rejected[192];
    assert(!gateway_button_take(&r,&w,18002,"id",100000,rejected,sizeof rejected));
    assert(!r.holding);
    ready(&w,true);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,18002));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,18002));
    w.gateway.hmi_open_permitted=GMR_GUARD_UNKNOWN;
    assert(!gateway_button_take(&r,&w,18002,"id",100000,rejected,sizeof rejected));
    ready(&w,true);
    w.gateway.ready=GMR_GUARD_UNKNOWN;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,18002));
    ready(&w,true);
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,18001));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,18002));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,18002));
    char frame[192];
    const char *id="11223344556677889900112233445566";
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,18002));
    assert(!gateway_take(&r,&w,18002));
    assert(gateway_button_take(&r,&w,18002,id,100000,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"press\"") && strstr(frame,"\"state\":\"ON\""));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,18010));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,18100));
    assert(gateway_button_take(&r,&w,18100,id,100098,frame,sizeof frame));
    assert(strstr(frame,"\"phase\":\"release\"") && strstr(frame,"\"state\":\"OFF\""));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,18200));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,19000));
    assert(gateway_button_take(&r,&w,19000,id,101000,frame,sizeof frame));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_HOLD,20000)); /* lost heartbeat */
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,21000));
    w.group_leak=GMR_WATER_WET;
    assert(!gateway_button_take(&r,&w,21000,id,103000,frame,sizeof frame));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,21001));
    w.group_leak=GMR_WATER_DRY;
    w.flow_lpm=1;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,21010));
    w.flow_lpm=0;
    w.valid=0;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,21020));
    w.valid=GMR_WATER_FLOW;
    for(unsigned t=0;t<=5000;t+=250){
        const comm_action_t cmd=t==0?COMM_MAIN_VALVE_OPEN_PRESS:t==5000?COMM_MAIN_VALVE_DISARM:COMM_MAIN_VALVE_HOLD;
        assert(gateway_queue(&r,&w,cmd,22000+t));
        assert(gateway_button_take(&r,&w,22000+t,id,104000+t,frame,sizeof frame));
        assert(strstr(frame,id) && !strstr(frame,"lock"));
        assert(!gateway_take(&r,&w,22000+t));
    }
    assert(strstr(frame,"\"phase\":\"complete\"") && strstr(frame,"\"ms\":5000"));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_DISARM,27001));
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_RELEASE,27002));
    assert(gateway_button_take(&r,&w,27002,id,109002,frame,sizeof frame));
    assert(gateway_observe(&r,"1",1,false,27006) && r.state==COMM_ACTION_SENT);
    w.revision++;
    w.protection=GMR_PROTECTION_DISARMED;
    w.relay=GMR_RELAY_ON;
    gateway_water(&r,&w,false,27007);
    assert(r.state==COMM_ACTION_SENT);
    w.relay=GMR_RELAY_OFF;
    assert(gateway_observe(&r,"0",1,false,27008));
    gateway_water(&r,&w,true,27008);
    assert(r.state==COMM_ACTION_SENT);
    gateway_water(&r,&w,false,27009);
    assert(r.state==COMM_ACTION_SENT);
    const char *ok="11223344556677889900112233445566:confirmed";
    gateway_receipt(&r,id,ok,strlen(ok),false,27009);
    w.relay=GMR_RELAY_ON;
    ready(&w,false);
    gateway_water(&r,&w,false,27009);
    assert(r.state==COMM_ACTION_OBSERVED);
    w.gateway.locked=GMR_GUARD_YES;
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,27010));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_ON,27011));
    assert(!gateway_queue(&r,&w,COMM_MAIN_VALVE_OFF,27011));
    w.protection=GMR_PROTECTION_ARMED;
    assert(!gateway_take(&r,&w,27012));
    assert(gateway_observe(&r,"0",1,false,27013));
    w.relay=GMR_RELAY_OFF;
    ready(&w,true);
    assert(gateway_queue(&r,&w,COMM_MAIN_VALVE_OPEN_PRESS,30999));
    assert(!gateway_button_take(&r,&w,31000,id,113000,frame,sizeof frame));
    gateway_disconnect(&r);
    assert(!r.known && !r.subscribed && !r.holding);
    return 0;
}
