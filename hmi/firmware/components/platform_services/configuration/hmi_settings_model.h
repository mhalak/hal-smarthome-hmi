#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t auto_seconds;
    uint32_t manual_seconds;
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

/* Version in high 16 bits, AUTO in next 16 bits, MANUAL in low 32 bits.
 * A single NVS key avoids independent partial updates of the two fields. */
static inline uint64_t hmi_settings_pack(hmi_settings_t s)
{
    return (UINT64_C(1)<<48)|((uint64_t)s.auto_seconds<<32)|s.manual_seconds;
}

static inline bool hmi_settings_unpack(uint64_t packed,hmi_settings_t *out)
{
    if(!out || (packed>>48)!=1)return false;
    hmi_settings_t s={(uint32_t)((packed>>32)&UINT64_C(0xffff)),(uint32_t)packed};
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
