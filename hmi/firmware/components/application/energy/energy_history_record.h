#pragma once
/* Saved form of the energy chart history, so the chart survives a restart.
 * Pure: no LVGL, storage or clock; host-tested in
 * hmi/tests/unit/test_energy_history_record.py.
 *
 * The history ring is kept by age, so it can be moved to another clock
 * (energy_history_rebase) without losing data. A saved record carries the slot
 * index it was taken at; restoring it on a history that runs on the same
 * clock (wall-clock UTC slots) puts every slot back in its place, and the time
 * the device was off stays a gap.
 *
 * Record v1/v2, little endian, fixed size ENERGY_HISTORY_RECORD_BYTES:
 *   u32 magic "EHR1", u16 version, u16 slots, u32 slot_ms, u64 current slot
 *   6 x (f32 average, u32 sample count): current slot pv, house, grid, phase 1-3
 *   (slots-1) x (f32 pv, house, grid, i16 phase 1-3 deciamperes)
 *   v1 stores oldest first. v2 indexes closed rows by UTC slot modulo slots-1.
 *   u32 CRC-32 (IEEE) of everything before it */
#include "energy_history.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ENERGY_HISTORY_RECORD_MAGIC=0x31524845u,   /* "EHR1" */
    ENERGY_HISTORY_RECORD_VERSION=2,
    ENERGY_HISTORY_RECORD_HEADER=20,
    ENERGY_HISTORY_RECORD_CURRENT=6*8,
    ENERGY_HISTORY_RECORD_SLOT=3*4+3*2,
    ENERGY_HISTORY_RECORD_BYTES=ENERGY_HISTORY_RECORD_HEADER+ENERGY_HISTORY_RECORD_CURRENT+
        (ENERGY_HISTORY_SLOTS-1)*ENERGY_HISTORY_RECORD_SLOT+4
};

static inline uint32_t energy_history_crc32(const uint8_t *p,size_t n)
{
    uint32_t c=0xFFFFFFFFu;
    for(size_t i=0;i<n;i++){
        c^=p[i];
        for(int k=0;k<8;k++)c=(c>>1)^(0xEDB88320u&(0u-(c&1u)));
    }
    return ~c;
}

static inline uint8_t *energy_history_put(uint8_t *p,uint64_t v,size_t bytes)
{
    for(size_t i=0;i<bytes;i++)p[i]=(uint8_t)(v>>(8*i));
    return p+bytes;
}

static inline uint64_t energy_history_get(const uint8_t **p,size_t bytes)
{
    uint64_t v=0;
    for(size_t i=0;i<bytes;i++)v|=(uint64_t)(*p)[i]<<(8*i);
    *p+=bytes;
    return v;
}

static inline uint8_t *energy_history_put_f32(uint8_t *p,float f)
{
    uint32_t u;
    memcpy(&u,&f,sizeof u);
    return energy_history_put(p,u,4);
}

static inline float energy_history_get_f32(const uint8_t **p)
{
    const uint32_t u=(uint32_t)energy_history_get(p,4);
    float f;
    memcpy(&f,&u,sizeof f);
    return f;
}

/* Start an empty history at slot, or move a started one to slot on another
 * clock: the newest slot (with its running average) becomes slot, and every
 * older slot keeps its age. */
static inline void energy_history_rebase(energy_history_t *h,uint64_t slot)
{
    if(!h)return;
    if(!h->started){
        energy_history_reset(h);
        h->started=true;
    }
    h->slot=slot;
    h->revision++;
}

/* Keep unchanged samples at fixed byte offsets across checkpoints, including
 * after reboot with a different RAM ring head. Avoid unsigned slot underflow. */
static inline size_t energy_history_row(uint64_t slot,size_t age)
{
    const size_t rows=ENERGY_HISTORY_SLOTS-1;
    return (slot%rows+rows-age)%rows;
}

/* Writes the record; returns ENERGY_HISTORY_RECORD_BYTES, or 0 when there is
 * nothing recorded yet or cap is too small. */
static inline size_t energy_history_encode(const energy_history_t *h,uint8_t *out,size_t cap)
{
    if(!h||!out||!h->started||cap<ENERGY_HISTORY_RECORD_BYTES)return 0;
    uint8_t *p=out;
    p=energy_history_put(p,ENERGY_HISTORY_RECORD_MAGIC,4);
    p=energy_history_put(p,ENERGY_HISTORY_RECORD_VERSION,2);
    p=energy_history_put(p,ENERGY_HISTORY_SLOTS,2);
    p=energy_history_put(p,ENERGY_HISTORY_SLOT_MS,4);
    p=energy_history_put(p,h->slot,8);
    const energy_history_sum_t *current[6]={&h->sum_pv,&h->sum_house,&h->sum_grid,
                                            &h->sum_phase[0],&h->sum_phase[1],&h->sum_phase[2]};
    for(size_t s=0;s<6;s++){
        p=energy_history_put_f32(p,energy_history_average(*current[s]));
        p=energy_history_put(p,current[s]->count,4);
    }
    uint8_t *rows=p;
    for(size_t age=ENERGY_HISTORY_SLOTS-1;age>=1;age--){
        p=rows+energy_history_row(h->slot,age)*ENERGY_HISTORY_RECORD_SLOT;
        const size_t i=(h->head+ENERGY_HISTORY_SLOTS-age)%ENERGY_HISTORY_SLOTS;
        p=energy_history_put_f32(p,h->pv[i]);
        p=energy_history_put_f32(p,h->house[i]);
        p=energy_history_put_f32(p,h->grid[i]);
        for(size_t k=0;k<3;k++)p=energy_history_put(p,(uint16_t)h->phase[k][i],2);
    }
    p=out+ENERGY_HISTORY_RECORD_BYTES-4;
    p=energy_history_put(p,energy_history_crc32(out,(size_t)(p-out)),4);
    return (size_t)(p-out);
}

static inline void energy_history_fill(float *slot,float saved)
{
    if(isnan(*slot)&&isfinite(saved))*slot=saved;
}

static inline void energy_history_fill_phase(int16_t *slot,int16_t saved)
{
    if(*slot==ENERGY_HISTORY_GAP)*slot=saved;
}

/* Merges a saved record into a started history running on the same clock as
 * the record. Saved slots only fill gaps: what this run measured wins. The
 * saved current slot joins the running average if it is still the current
 * slot. Apply a record once. Returns false, changing nothing, for a malformed
 * record or one taken after the history's current slot. */
static inline bool energy_history_restore(energy_history_t *h,const uint8_t *in,size_t n)
{
    if(!h||!in||!h->started||n!=ENERGY_HISTORY_RECORD_BYTES)return false;
    const uint8_t *crc_at=in+n-4;
    if(energy_history_get(&crc_at,4)!=energy_history_crc32(in,n-4))return false;
    const uint8_t *p=in;
    if(energy_history_get(&p,4)!=ENERGY_HISTORY_RECORD_MAGIC)return false;
    const uint16_t version=(uint16_t)energy_history_get(&p,2);
    if((version!=1&&version!=ENERGY_HISTORY_RECORD_VERSION)||
       energy_history_get(&p,2)!=ENERGY_HISTORY_SLOTS||
       energy_history_get(&p,4)!=ENERGY_HISTORY_SLOT_MS)return false;
    const uint64_t saved_slot=energy_history_get(&p,8);
    if(saved_slot>h->slot)return false;
    h->revision++;                      /* old slots and the running average are about to change */
    const uint64_t delta=h->slot-saved_slot;
    float average[6];
    uint32_t count[6];
    for(size_t s=0;s<6;s++){
        average[s]=energy_history_get_f32(&p);
        count[s]=(uint32_t)energy_history_get(&p,4);
    }
    if(delta>=ENERGY_HISTORY_SLOTS)return true;
    const uint8_t *rows=p;
    for(size_t age=ENERGY_HISTORY_SLOTS-1;age>=1;age--){
        if(version==2)p=rows+energy_history_row(saved_slot,age)*ENERGY_HISTORY_RECORD_SLOT;
        const float pv=energy_history_get_f32(&p),house=energy_history_get_f32(&p),grid=energy_history_get_f32(&p);
        int16_t phase[3];
        for(size_t k=0;k<3;k++)phase[k]=(int16_t)(uint16_t)energy_history_get(&p,2);
        const uint64_t target=delta+age;
        if(target>=ENERGY_HISTORY_SLOTS)continue;
        const size_t i=(h->head+ENERGY_HISTORY_SLOTS-(size_t)target)%ENERGY_HISTORY_SLOTS;
        energy_history_fill(&h->pv[i],pv);
        energy_history_fill(&h->house[i],house);
        energy_history_fill(&h->grid[i],grid);
        for(size_t k=0;k<3;k++)energy_history_fill_phase(&h->phase[k][i],phase[k]);
    }
    energy_history_sum_t *current[6]={&h->sum_pv,&h->sum_house,&h->sum_grid,
                                      &h->sum_phase[0],&h->sum_phase[1],&h->sum_phase[2]};
    for(size_t s=0;s<6;s++){
        if(!count[s]||!isfinite(average[s]))continue;
        if(delta==0){
            current[s]->sum+=(double)average[s]*count[s];
            current[s]->count+=count[s];
            continue;
        }
        const size_t i=(h->head+ENERGY_HISTORY_SLOTS-(size_t)delta)%ENERGY_HISTORY_SLOTS;
        if(s<3){
            float *slot[3]={h->pv,h->house,h->grid};
            energy_history_fill(&slot[s][i],average[s]);
        }else energy_history_fill_phase(&h->phase[s-3][i],energy_history_deciamps(average[s]));
    }
    return true;
}

/* The clock the history runs on. It starts on the monotonic boot clock, so
 * the chart works without a wall clock, and moves to UTC once, the first time
 * a trusted UTC reading arrives; from then the offset is fixed for this run,
 * so later clock corrections never make the history jump. Only a history on
 * UTC is saved, every ENERGY_HISTORY_SAVE_MS of uptime. */
enum { ENERGY_HISTORY_SAVE_MS=15*60*1000 };
typedef struct {
    bool utc;
    uint64_t offset_ms;         /* UTC minus monotonic, once utc */
    uint64_t next_save_ms;      /* monotonic */
} energy_history_clock_t;

static inline void energy_history_clock_init(energy_history_clock_t *c)
{
    if(c)*c=(energy_history_clock_t){false,0,0};
}

/* Switches to UTC; true only on the switch itself. A UTC reading at or before
 * the monotonic time is not a wall clock. */
static inline bool energy_history_clock_use_utc(energy_history_clock_t *c,uint64_t mono_ms,int64_t utc_ms)
{
    if(!c||c->utc||utc_ms<0||(uint64_t)utc_ms<=mono_ms)return false;
    c->utc=true;
    c->offset_ms=(uint64_t)utc_ms-mono_ms;
    c->next_save_ms=mono_ms+ENERGY_HISTORY_SAVE_MS;
    return true;
}

static inline uint64_t energy_history_clock_now(const energy_history_clock_t *c,uint64_t mono_ms)
{
    return c&&c->utc?mono_ms+c->offset_ms:mono_ms;
}

/* True when a save is due; the next one is then ENERGY_HISTORY_SAVE_MS later. */
static inline bool energy_history_save_due(energy_history_clock_t *c,uint64_t mono_ms)
{
    if(!c||!c->utc||mono_ms<c->next_save_ms)return false;
    c->next_save_ms=mono_ms+ENERGY_HISTORY_SAVE_MS;
    return true;
}

#ifdef __cplusplus
}
#endif
