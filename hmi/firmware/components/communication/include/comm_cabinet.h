#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    OUTPUT_UNMAPPED,OUTPUT_OFFLINE,OUTPUT_WAITING,OUTPUT_READY,
    OUTPUT_PENDING,OUTPUT_OBSERVED,OUTPUT_REJECTED,OUTPUT_UNCONFIRMED,
    OUTPUT_READ_ONLY,OUTPUT_ACCEPTED,
    OUTPUT_REFRESHING /* Same live offer, waiting for a new sample. Still read-only. */
} comm_output_status_t;
typedef struct {comm_output_status_t status; bool known,cached,on,read_only; uint32_t session;} comm_output_t;

bool comm_cabinet_water(const char *id,const char *address);
/* Watch and read belong to the same GUI task. Close with watch(NULL,NULL).
 * A read may finish opening that same watch after service lock contention. */
void comm_cabinet_watch(const char *id,const char *address);
comm_output_t comm_cabinet_read(const char *id,const char *address);
/* Supply the feedback session shown when the user began pressing. */
bool comm_cabinet_set(const char *id,const char *address,bool on,uint32_t session);
