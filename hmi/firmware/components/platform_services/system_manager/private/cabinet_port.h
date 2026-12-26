#pragma once
#include "cabinet_commands.h"
#include "comm_cabinet.h"

/* Compose Cabinet with the commissioned driver. The protected Water
 * output is never a direct MQTT output. */
static bool cabinet_water_pending;

static void cabinet_watch_output(const char *id,const char *address)
{
    cabinet_water_pending=false;
    comm_cabinet_watch(id,address);
}

static cab_relay_state_t cabinet_water_state(void)
{
    cab_relay_state_t s={.status=CAB_RELAY_PROTECTED};
#ifdef CONFIG_HMI_PANEL_DEV_REQUEST_ONLY
    uint64_t now;
    if(!monotonic_ms(&now) || !hmi_time_utc_trusted())return s;
    const gmr_water_t w=gmr_water_read(now);
    if(!gmr_water_control_fresh(&w,now) || w.relay==GMR_RELAY_UNKNOWN)return s;
    s.known=true;
    s.session=w.manual_session;
    s.on=w.relay==GMR_RELAY_ON;
    const product_valve_state_t result=poll_valve();
    if(result==PRODUCT_VALVE_OFFLINE)s.status=CAB_RELAY_OFFLINE;
    else if(result==PRODUCT_VALVE_PENDING)s.status=CAB_RELAY_PENDING;
    else if(cabinet_water_pending && result==PRODUCT_VALVE_REJECTED)s.status=CAB_RELAY_REJECTED;
    else if(cabinet_water_pending && result!=PRODUCT_VALVE_OBSERVED)s.status=CAB_RELAY_UNCONFIRMED;
    else{
        s.allow_on=!s.on && gmr_water_manual_on(&w);
        s.allow_off=s.on && gmr_water_can_stop(&w);
        if(!s.session)s.allow_on=s.allow_off=false;
        if(cabinet_water_pending && result==PRODUCT_VALVE_OBSERVED)s.status=CAB_RELAY_OBSERVED;
        else if(s.allow_on || s.allow_off)s.status=CAB_RELAY_READY;
    }
#endif
    return s;
}

static cab_relay_state_t cabinet_read_output(const char *id,const char *address)
{
    if(comm_cabinet_water(id,address))
        return cabinet_water_state();
    const comm_output_t s=comm_cabinet_read(id,address);
    static const cab_relay_status_t states[]={
        [OUTPUT_UNMAPPED]=CAB_RELAY_UNMAPPED,[OUTPUT_OFFLINE]=CAB_RELAY_OFFLINE,
        [OUTPUT_WAITING]=CAB_RELAY_WAITING,[OUTPUT_READY]=CAB_RELAY_READY,
        [OUTPUT_PENDING]=CAB_RELAY_PENDING,[OUTPUT_OBSERVED]=CAB_RELAY_OBSERVED,
        [OUTPUT_REJECTED]=CAB_RELAY_REJECTED,[OUTPUT_UNCONFIRMED]=CAB_RELAY_UNCONFIRMED,
        [OUTPUT_READ_ONLY]=CAB_RELAY_DISABLED,[OUTPUT_ACCEPTED]=CAB_RELAY_ACCEPTED,
        [OUTPUT_REFRESHING]=CAB_RELAY_REFRESHING
    };
    return (cab_relay_state_t){.status=states[s.status],.session=s.session,.known=s.known,.cached=s.cached,
        .on=s.on,.allow_on=!s.read_only && !s.on,.allow_off=!s.read_only && s.on};
}

static bool cabinet_submit_output(const char *id,const char *address,bool on,uint32_t session)
{
    const cab_relay_state_t state=cabinet_read_output(id,address);
    if(state.session!=session || !cab_relay_can_set(state,on))return false;
    if(comm_cabinet_water(id,address)){
        /* Same explicit ON and OFF requests as Water. Never DISARM here. */
        if(!session)return false;
        cabinet_water_pending=submit_valve_checked(on?PRODUCT_VALVE_ON:PRODUCT_VALVE_OFF,session);
        return cabinet_water_pending;
    }
    return comm_cabinet_set(id,address,on,session);
}

static const cab_relay_port_t cabinet_port={
    .watch=cabinet_watch_output,.poll=cabinet_read_output,.submit=cabinet_submit_output
};
