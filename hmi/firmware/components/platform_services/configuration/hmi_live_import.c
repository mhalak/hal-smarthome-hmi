#include "hmi_live_editor.h"
#include <string.h>

/* LVGL thread only. One extra byte detects concatenated or oversized frames. */
static hmi_import_read_fn reader;
static uint8_t frame[HMI_LIVE_IMPORT_V2_SIZE+1];
static size_t used;
static bool armed;

void hmi_import_stop(void)
{
    volatile uint8_t *p=frame;
    for(size_t i=0;i<sizeof frame;i++)p[i]=0;
    used=0;
    armed=false;
}

void hmi_import_bind(hmi_import_read_fn read_bytes)
{
    hmi_import_stop();
    reader=read_bytes;
}

bool hmi_import_start(void)
{
    hmi_import_stop();
    armed=reader && reader(NULL,0)==0;
    return armed;
}

static hmi_import_result_t finish(hmi_import_result_t result)
{
    hmi_import_stop();
    return result;
}

hmi_import_result_t hmi_import_poll(uint32_t elapsed_ms)
{
    if(!armed)return HMI_IMPORT_ERROR;
    if(elapsed_ms>=30000)return finish(HMI_IMPORT_TIMEOUT);
    const size_t room=sizeof frame-used;
    int n=reader(frame+used,room);
    if(n<0 || (size_t)n>=room)return finish(HMI_IMPORT_ERROR);
    used+=(size_t)n;
    if(used<8)return HMI_IMPORT_WAIT;
    size_t expected;
    if(!memcmp(frame,"HIM1HLC3",8))expected=HMI_LIVE_IMPORT_SIZE;
    else if(!memcmp(frame,"HIM1HLC2",8))expected=HMI_LIVE_IMPORT_V2_SIZE;
    else if(!memcmp(frame,"HIM1HLC1",8))expected=HMI_LIVE_IMPORT_V1_SIZE;
    else return finish(HMI_IMPORT_ERROR);
    if(used>expected)return finish(HMI_IMPORT_ERROR);
    /* Require one empty poll after the last fragment. */
    if(used<expected || n)return HMI_IMPORT_WAIT;
    return finish(hmi_live_editor_stage_import(frame,used)?HMI_IMPORT_READY:HMI_IMPORT_ERROR);
}
