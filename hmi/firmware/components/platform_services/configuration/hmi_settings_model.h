#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t auto_seconds;
    uint32_t manual_seconds;
    bool battery_node;          /* Energy: use installed battery telemetry */
    bool solar_node;            /* Energy: use installed solar telemetry (default on) */
    uint32_t grid_limit_dkw;    /* Energy: grid connection limit, 0.1 kW units */
    uint32_t phase_fuse_a;      /* Energy: fuse per phase in A */
} hmi_settings_t;

typedef struct {
    hmi_settings_t effective,draft;
    bool open;
} hmi_settings_session_t;

typedef enum { HMI_SETTING_AUTO,HMI_SETTING_MANUAL,HMI_SETTING_GRID_LIMIT,
               HMI_SETTING_PHASE_FUSE } hmi_setting_field_t;
typedef enum { HMI_SETTINGS_APPLIED,HMI_SETTINGS_NOT_OPEN,HMI_SETTINGS_INVALID,
               HMI_SETTINGS_SAVE_FAILED } hmi_settings_result_t;
typedef bool (*hmi_settings_save_fn)(void *,hmi_settings_t);

enum {
    HMI_AUTO_MIN=1,HMI_AUTO_MAX=3600,
    HMI_MANUAL_MIN=1,HMI_MANUAL_MAX=86400,
    /* Grid connection limit, 1.0 - 100.0 kW in 0.1 kW steps. */
    HMI_GRID_LIMIT_MIN=10,HMI_GRID_LIMIT_MAX=1000,HMI_GRID_LIMIT_DEFAULT=132,
    /* Fuse per phase, 6 - 63 A in 1 A steps. */
    HMI_PHASE_FUSE_MIN=6,HMI_PHASE_FUSE_MAX=63,HMI_PHASE_FUSE_DEFAULT=25
};

static inline bool hmi_settings_valid(hmi_settings_t s)
{
    return s.auto_seconds>=HMI_AUTO_MIN && s.auto_seconds<=HMI_AUTO_MAX &&
           s.manual_seconds>=HMI_MANUAL_MIN && s.manual_seconds<=HMI_MANUAL_MAX &&
           s.grid_limit_dkw>=HMI_GRID_LIMIT_MIN && s.grid_limit_dkw<=HMI_GRID_LIMIT_MAX &&
           s.phase_fuse_a>=HMI_PHASE_FUSE_MIN && s.phase_fuse_a<=HMI_PHASE_FUSE_MAX;
}

/* Version in high 16 bits, AUTO in next 16 bits, then the low 32 bits:
 * version 1 holds MANUAL only; version 2 adds the battery node in bit 31 and
 * MANUAL in bits 0-30; version 3 adds the solar node in bit 30 and keeps
 * MANUAL in bits 0-29; version 4 adds the grid limit in bits 17-29 and keeps
 * MANUAL in bits 0-16. Version 5 repacks every field to add the phase fuse:
 * fuse in bits 42-47, AUTO in 30-41, battery node in 29, solar node in 28,
 * grid limit in 17-27 and MANUAL in 0-16. A single NVS key avoids partial
 * updates of the fields. Older records still load with the defaults of the
 * newer fields: battery node off, solar node on, grid limit
 * HMI_GRID_LIMIT_DEFAULT, phase fuse HMI_PHASE_FUSE_DEFAULT. */
static inline uint64_t hmi_settings_pack(hmi_settings_t s)
{
    return (UINT64_C(5)<<48)|((uint64_t)(s.phase_fuse_a&0x3fu)<<42)|
           ((uint64_t)(s.auto_seconds&0xfffu)<<30)|
           ((uint64_t)(s.battery_node?1u:0u)<<29)|
           ((uint64_t)(s.solar_node?1u:0u)<<28)|
           ((uint64_t)(s.grid_limit_dkw&0x7ffu)<<17)|(s.manual_seconds&0x1ffffu);
}

static inline bool hmi_settings_unpack(uint64_t packed,hmi_settings_t *out)
{
    const uint64_t version=packed>>48;
    if(!out || version<1 || version>5)return false;
    hmi_settings_t s={(uint32_t)((packed>>32)&UINT64_C(0xffff)),(uint32_t)packed,false,true,
                      HMI_GRID_LIMIT_DEFAULT,HMI_PHASE_FUSE_DEFAULT};
    if(version==5){
        s.phase_fuse_a=(uint32_t)((packed>>42)&UINT64_C(0x3f));
        s.auto_seconds=(uint32_t)((packed>>30)&UINT64_C(0xfff));
        s.battery_node=(packed>>29)&1u;
        s.solar_node=(packed>>28)&1u;
        s.grid_limit_dkw=(uint32_t)((packed>>17)&UINT64_C(0x7ff));
        s.manual_seconds=(uint32_t)(packed&UINT64_C(0x1ffff));
        if(!hmi_settings_valid(s))return false;
        *out=s;
        return true;
    }
    if(version>=2){
        s.battery_node=(packed>>31)&1u;
        s.manual_seconds&=UINT32_C(0x7fffffff);
    }
    if(version>=3){
        s.solar_node=(packed>>30)&1u;
        s.manual_seconds&=UINT32_C(0x3fffffff);
    }
    if(version>=4){
        s.grid_limit_dkw=(uint32_t)((packed>>17)&UINT64_C(0x1fff));
        s.manual_seconds&=UINT32_C(0x1ffff);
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
    }else if(field==HMI_SETTING_GRID_LIMIT){
        value=&s->draft.grid_limit_dkw;min=HMI_GRID_LIMIT_MIN;max=HMI_GRID_LIMIT_MAX;
    }else if(field==HMI_SETTING_PHASE_FUSE){
        value=&s->draft.phase_fuse_a;min=HMI_PHASE_FUSE_MIN;max=HMI_PHASE_FUSE_MAX;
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
