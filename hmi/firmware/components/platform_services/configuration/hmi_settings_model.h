#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t auto_seconds;
    uint32_t manual_seconds;
    bool battery_node;          /* Energy: show the stationary battery node */
    bool solar_node;            /* Energy: show the solar plant (default on) */
} hmi_settings_t;

typedef struct {
    hmi_settings_t effective,draft;
    bool open;
} hmi_settings_session_t;

typedef enum { HMI_SETTING_AUTO,HMI_SETTING_MANUAL } hmi_setting_field_t;
typedef enum { HMI_SETTINGS_APPLIED,HMI_SETTINGS_NOT_OPEN,HMI_SETTINGS_INVALID,
               HMI_SETTINGS_SAVE_FAILED } hmi_settings_result_t;
typedef bool (*hmi_settings_save_fn)(void *,hmi_settings_t);

enum {
    HMI_AUTO_MIN=1,HMI_AUTO_MAX=3600,
    HMI_MANUAL_MIN=1,HMI_MANUAL_MAX=86400
};

static inline bool hmi_settings_valid(hmi_settings_t s)
{
    return s.auto_seconds>=HMI_AUTO_MIN && s.auto_seconds<=HMI_AUTO_MAX &&
           s.manual_seconds>=HMI_MANUAL_MIN && s.manual_seconds<=HMI_MANUAL_MAX;
}

/* Version in high 16 bits, AUTO in next 16 bits, then the low 32 bits:
 * version 1 holds MANUAL only; version 2 adds the battery node in bit 31 and
 * MANUAL in bits 0-30; version 3 adds the solar node in bit 30 and keeps
 * MANUAL in bits 0-29. A single NVS key avoids partial updates of the fields.
 * Older records still load with the defaults of the newer fields: battery
 * node off, solar node on. */
static inline uint64_t hmi_settings_pack(hmi_settings_t s)
{
    return (UINT64_C(3)<<48)|((uint64_t)s.auto_seconds<<32)|
           ((uint64_t)(s.battery_node?1u:0u)<<31)|
           ((uint64_t)(s.solar_node?1u:0u)<<30)|s.manual_seconds;
}

static inline bool hmi_settings_unpack(uint64_t packed,hmi_settings_t *out)
{
    const uint64_t version=packed>>48;
    if(!out || version<1 || version>3)return false;
    hmi_settings_t s={(uint32_t)((packed>>32)&UINT64_C(0xffff)),(uint32_t)packed,false,true};
    if(version>=2){
        s.battery_node=(packed>>31)&1u;
        s.manual_seconds&=UINT32_C(0x7fffffff);
    }
    if(version>=3){
        s.solar_node=(packed>>30)&1u;
        s.manual_seconds&=UINT32_C(0x3fffffff);
    }
    if(!hmi_settings_valid(s))return false;
    *out=s;
    return true;
}

static inline void hmi_settings_begin(hmi_settings_session_t *s)
{
    s->draft=s->effective;
    s->open=true;
}

static inline void hmi_settings_discard(hmi_settings_session_t *s)
{
    s->draft=s->effective;
    s->open=false;
}

static inline void hmi_settings_adjust(hmi_settings_session_t *s,
                                       hmi_setting_field_t field,int32_t delta)
{
    if(!s->open)return;
    uint32_t *value;
    uint32_t min,max;
    if(field==HMI_SETTING_AUTO){
        value=&s->draft.auto_seconds;min=HMI_AUTO_MIN;max=HMI_AUTO_MAX;
    }else if(field==HMI_SETTING_MANUAL){
        value=&s->draft.manual_seconds;min=HMI_MANUAL_MIN;max=HMI_MANUAL_MAX;
    }else return;
    int64_t next=(int64_t)*value+delta;
    if(next<min)next=min;
    if(next>max)next=max;
    *value=(uint32_t)next;
}

static inline void hmi_settings_set_battery_node(hmi_settings_session_t *s,bool enabled)
{
    if(s->open)s->draft.battery_node=enabled;
}

static inline void hmi_settings_set_solar_node(hmi_settings_session_t *s,bool shown)
{
    if(s->open)s->draft.solar_node=shown;
}

static inline hmi_settings_result_t hmi_settings_apply(hmi_settings_session_t *s,
                                                        hmi_settings_save_fn save,
                                                        void *context)
{
    if(!s->open)return HMI_SETTINGS_NOT_OPEN;
    if(!hmi_settings_valid(s->draft))return HMI_SETTINGS_INVALID;
    if(!save || !save(context,s->draft))return HMI_SETTINGS_SAVE_FAILED;
    s->effective=s->draft;
    s->open=false;
    return HMI_SETTINGS_APPLIED;
}
