#ifndef SMARTHOME_GMR_DATA_H
#define SMARTHOME_GMR_DATA_H
#include "gmr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared non-owning registry; never destroy it. NULL means allocation failed. */
gmr_t *gmr_global(void);

gmr_result_t gmr_read(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,uint64_t now_ms,gmr_sample_t *out);
gmr_result_t gmr_read_batch(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                            uint64_t now_ms,gmr_sample_t *out,gmr_versions_t *versions);
/* Revision-fenced batches for operations that resolved handles or descriptors earlier (for
 * example from gmr_find_by_modbus). The fence is checked under the same lock as the operation, so
 * there is no gap between the check and the use: if the structural revision is not exactly
 * `expected_revision`, nothing is read or written and GMR_CONFLICT is returned (the same
 * convention as the membership replacement). Value writes never change the revision. Otherwise
 * identical to gmr_read_batch / gmr_write_batch. */
gmr_result_t gmr_read_batch_fenced(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                                   uint64_t now_ms,uint64_t expected_revision,gmr_sample_t *out,
                                   gmr_versions_t *versions);
gmr_result_t gmr_write_batch_fenced(gmr_t *r,gmr_actor_t actor,const gmr_update_t *updates,size_t count,
                                    uint64_t expected_revision);
gmr_result_t gmr_write(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,const gmr_sample_t *sample);
gmr_result_t gmr_write_batch(gmr_t *r,gmr_actor_t actor,const gmr_update_t *updates,size_t count);
gmr_result_t gmr_read_logical(gmr_t *r,gmr_actor_t actor,uint32_t index,uint64_t now_ms,gmr_logical_t *out);
gmr_result_t gmr_write_logical(gmr_t *r,gmr_actor_t actor,uint32_t index,const gmr_sample_t *sample);

/* Coalesced change notification. Atomic list of readable handles changed since
 * watermark; if too small, return required count without advancing through.
 * Callers watch revision separately for structural changes. No callbacks/locks
 * cross the API boundary. */
gmr_result_t gmr_changes_since(gmr_t *r,gmr_actor_t actor,uint64_t since,
                               gmr_handle_t *out,size_t cap,size_t *written,uint64_t *through);

#ifdef __cplusplus
}
#endif
#endif
