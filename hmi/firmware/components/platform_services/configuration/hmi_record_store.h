#ifndef HMI_RECORD_STORE_H
#define HMI_RECORD_STORE_H
#include "hmi_storage_port.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const hmi_storage_port_t *port;
    const char *ns,*key;
    size_t max_bytes;
} hmi_record_store_t;
typedef struct { const uint8_t *bytes;size_t size; } hmi_record_view_t;
typedef enum {
    HMI_RECORD_NEW=0,HMI_RECORD_OLD,HMI_RECORD_RECOVERY_REQUIRED,HMI_RECORD_BAD_ARGUMENT
} hmi_record_outcome_t;
typedef struct {
    hmi_storage_result_t before_read,after_read,commit_result;
    bool commit_attempted,after_read_attempted;
} hmi_record_store_report_t;
/* Reconcile one serialized record. The caller validates both immutable
 * canonical records and holds the structural reservation until completion.
 * expected_old={NULL,0} denotes explicitly known absence. Candidate cannot
 * be absent. Scratch must have max_bytes capacity and not alias inputs,
 * report, or store. The port/context and key are exclusively owned by the
 * calling manager during this operation, including across read-back.
 * NEW: exact candidate observed, including idempotent retry.
 * OLD: exact expected old (or known absence) observed after attempted commit.
 * RECOVERY_REQUIRED: neither verified state; do not activate or overwrite.
 * No storage write if preflight reads unknown contents. Always read back after
 * an attempted commit regardless of returned status. This is observation of
 * durable state through the provider, not a physical power-fail guarantee.
 * No GMR dependency, allocation, callbacks except storage, or registry lock.
 * BAD_ARGUMENT leaves report unchanged. */
hmi_record_outcome_t hmi_record_store_reconcile(const hmi_record_store_t *store,
    hmi_record_view_t expected_old,hmi_record_view_t candidate,
    uint8_t *scratch,size_t scratch_cap,hmi_record_store_report_t *report);
#ifdef __cplusplus
}
#endif
#endif
