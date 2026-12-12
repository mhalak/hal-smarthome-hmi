#ifndef HMI_TASK_LOAD_H
#define HMI_TASK_LOAD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Portable arithmetic behind the CPU, stack and rate diagnostics. Inputs are plain
 * samples taken by the ESP-IDF collector; nothing here touches the OS. */
enum { HMI_TASK_NAME_CAP=16,HMI_TASK_CORES=2 };
typedef struct {
    char name[HMI_TASK_NAME_CAP];
    uint32_t runtime;           /* cumulative run-time counter, wraps at 2^32 */
    uint32_t stack_free_bytes;
} hmi_task_sample_t;
typedef struct {
    bool cpu_known;
    uint8_t core_load_pct[HMI_TASK_CORES];
    uint8_t busiest_pct;
    char busiest[HMI_TASK_NAME_CAP];
    bool stack_known;
    uint32_t stack_min_free_bytes;
    char stack_min[HMI_TASK_NAME_CAP];
} hmi_task_load_t;
/* Idle tasks are named "IDLE0" / "IDLE1". total_delta is the elapsed run-time between the two
 * samples (same unit as the per-task counters). CPU is unknown without a previous sample, with
 * a zero elapsed time, or when an idle task is missing from either sample; stack is computed
 * from the current sample alone. Unsigned subtraction makes a single counter wrap harmless. */
void hmi_task_load_compute(const hmi_task_sample_t *prev,size_t prev_count,
    const hmi_task_sample_t *cur,size_t cur_count,uint32_t total_delta,hmi_task_load_t *out);
/* Events per second x10 between two samples; false when no time elapsed or the counter went backwards. */
bool hmi_rate_per_s_x10(uint32_t previous,uint32_t current,uint64_t elapsed_ms,uint32_t *out);

/* Zero samples means unavailable. Durations use unsigned microsecond deltas.
 * The end timestamp is modulo 2^32, like the short sampling windows. */
typedef struct { uint32_t count,total,peak,at; } sampling_cost_t;

static inline void sampling_cost_add(sampling_cost_t *cost,uint32_t start,uint32_t end)
{
    const uint32_t dt=end-start;
    if(!cost->count||dt>cost->peak){
        cost->peak=dt;
        cost->at=end;
    }
    cost->count++;
    cost->total+=dt;
}
#endif
