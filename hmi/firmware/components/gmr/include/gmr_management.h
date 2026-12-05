#ifndef SMARTHOME_GMR_MANAGEMENT_H
#define SMARTHOME_GMR_MANAGEMENT_H
#include "gmr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Allocate once with explicit capacity, no allocations during read/write/register.
 * Destroy only when all users have stopped. The shared lazy instance is exposed by gmr_data.h. */
gmr_t *gmr_create(size_t capacity);
void gmr_destroy(gmr_t *registry);
size_t gmr_storage_bytes(size_t capacity);

/* Registration is an internal management API (not remotely callable). Names use
 * lowercase ASCII dot-separated identifiers; display text is independent.
 * Compatible duplicate registration is idempotent. Explicit slots are stable;
 * auto slots are boot-local until the persistent allocator in #53. */
gmr_result_t gmr_register(gmr_t *r,const gmr_descriptor_t *d,gmr_handle_t *out);

/* Reserve one immutable dynamic handle interval and physical word interval.
 * A descriptor with Modbus mapping must start at its assigned stride base.
 * The caller obtains placements from the stable ledger; this API does not
 * allocate addresses. The entire interval (including empty slots) is reserved
 * against ordinary registration. No production range is implied. */
typedef struct {
    gmr_handle_t first_handle;
    uint16_t slots,base_address,stride_words;
} gmr_dynamic_range_t;

/* Nonmutating preflight under the registry lock; same validation as replacement.
 * Does not reserve the revision for future I/O. Activation must still use CAS
 * or a separately serialized structural management transaction. */
gmr_result_t gmr_validate_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
                                 uint64_t expected_revision,
                                 const gmr_descriptor_t *items,size_t count);

/* Trusted management only. Replace the COMPLETE active dynamic set under
 * the registry mutex, conditional on expected_revision (structural CAS).
 * Inputs are immutable, borrowed for this call and non-overlapping with out.
 * Existing dynamic identity/slot/type/mapping/policy is immutable; only display
 * name may change. Removed identities leave boot-local tombstones; reactivation
 * starts MISSING. Static entries and retained samples are unchanged.
 * No allocation or I/O. Any error leaves registry and out_revision unchanged.
 * Structural revision advances once on change, not on identical replay; sample
 * generation is unchanged. Observers must check revision and refresh handles.
 * Not ISR-safe. Persistence, authenticated provisioning and producer revision
 * fencing across reactivation remain the management/transport caller's job. */
gmr_result_t gmr_replace_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
                                 uint64_t expected_revision,
                                 const gmr_descriptor_t *items,size_t count,
                                 uint64_t *out_revision);

/* Two-phase structural transaction for a trusted, serialized management owner.
 * Prepare copies the candidate and validates under lock, then reserves the
 * structural revision; all registration/replacement attempts are refused
 * until commit/abort. Ordinary data access and expiry continue. No mutex is
 * held across storage I/O. Token is local to this registry lifetime, not a
 * credential. Caller must complete or abort and must not destroy the registry
 * while a transaction is in flight.
 * Commit uses the validated owned copy, preserves latest retained samples,
 * and advances revision even when descriptors are identical (manifest-only
 * metadata changes). No allocation or failure-prone validation in commit.
 * Abort leaves membership/revision unchanged. Invalid/stale tokens fail closed.
 * Same-revision retry, durable tombstones on reboot and storage reconciliation
 * belong to the persistence owner; this API performs no I/O itself. */
typedef uint64_t gmr_structural_token_t;
gmr_result_t gmr_prepare_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
    uint64_t expected_revision,const gmr_descriptor_t *items,size_t count,
    gmr_structural_token_t *token);
/* Durable-history variant: items[0..active_count) are active descriptors;
 * the remaining items are inactive identities reconstructed from the ledger
 * and trusted schema. Validate all identities together, including conflicts
 * with static entries, and require every previously known dynamic identity
 * to remain in history. Inactive descriptors reserve names/slots but are
 * never readable/writable or counted as active. Commit restores them under
 * the same lock as active membership, including at cold boot. */
gmr_result_t gmr_prepare_dynamic_history(gmr_t *r,const gmr_dynamic_range_t *range,
    uint64_t expected_revision,const gmr_descriptor_t *items,size_t active_count,
    size_t total_count,gmr_structural_token_t *token);
gmr_result_t gmr_commit_dynamic(gmr_t *r,gmr_structural_token_t token,uint64_t *out_revision);
gmr_result_t gmr_abort_dynamic(gmr_t *r,gmr_structural_token_t token);

/* Read checks age without modifying state; owner calls expire periodically to
 * make quality transitions visible to change observers. Source loss is reported
 * by an explicit batch write of non-valid quality, never by heartbeat refresh. */
gmr_result_t gmr_expire(gmr_t *r,uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
