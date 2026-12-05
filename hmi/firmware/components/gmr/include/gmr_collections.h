#ifndef SMARTHOME_GMR_COLLECTIONS_H
#define SMARTHOME_GMR_COLLECTIONS_H
#include "gmr_ledger.h"
#ifdef __cplusplus
extern "C" {
#endif

enum {
    GMR_COLLECTION_ID_CAP=32,
    GMR_COLLECTION_MAX_SCHEMAS=16,
    GMR_COLLECTION_MAX_FIELDS=32,
    GMR_COLLECTION_MAX_METADATA=8,
    GMR_COLLECTION_MAX_RESERVED_RANGES=32
};
/* Trusted firmware schema. The remote manifest cannot set field types,
 * permissions, units, freshness or bounds. IDs are immutable machine keys. */
typedef struct {
    char id[GMR_COLLECTION_ID_CAP];
    char unit[GMR_UNIT_CAP];
    gmr_type_t type;
    uint32_t read_mask,write_mask,max_age_ms;
    bool range_enabled;
    double min,max;
} gmr_collection_field_t;
/* Instance metadata is configuration, never a live signal or permission grant.
 * Supported types are BOOL, I32, U32, F32, F64 and bounded UTF-8 TEXT. */
typedef struct {
    char id[GMR_COLLECTION_ID_CAP];
    gmr_type_t type;
    bool required;
} gmr_collection_meta_def_t;
typedef struct {
    char id[GMR_COLLECTION_ID_CAP];
    gmr_type_t type;
    gmr_value_t value;
} gmr_collection_meta_t;
typedef struct {
    char id[GMR_GROUP_CAP]; /* canonical dotted schema name, e.g. climate.zones */
    uint32_t version;
    const gmr_collection_field_t *fields;
    size_t field_count;
    const gmr_collection_meta_def_t *metadata;
    size_t metadata_count;
} gmr_collection_schema_t;
typedef struct {
    char id[GMR_COLLECTION_ID_CAP]; /* one canonical segment */
    char label[GMR_DISPLAY_CAP];   /* nonempty UTF-8 display label; not identity */
    const gmr_collection_meta_t *metadata;
    size_t metadata_count;
} gmr_collection_instance_t;
typedef struct {
    char schema_id[GMR_GROUP_CAP];
    uint32_t schema_version;
    const gmr_collection_instance_t *instances;
    size_t instance_count;
} gmr_collection_manifest_entry_t;
typedef struct {
    uint64_t revision;
    const gmr_collection_manifest_entry_t *entries;
    size_t entry_count;
} gmr_collection_manifest_t;

/* Plan a COMPLETE desired set of dynamic identities for the stable ledger.
 * Each trusted schema must occur exactly once, including empty collections.
 * All inputs are borrowed, immutable and valid for this call; output does not
 * overlap inputs. Caller serializes management. No allocation, I/O, registry
 * mutation, address assignment or revision activation occurs here.
 * On success output is sorted by canonical name. On insufficient capacity,
 * return BUFFER_TOO_SMALL and required count (including sizing call with
 * out=NULL, cap=0). Other failures leave output and written untouched.
 * Candidate count cannot exceed GMR_MAX_CAPACITY; caller must also validate
 * reserved ranges, registry capacity, tombstones and revision against ledger.
 * Revision is only checked for nonzero here. Apply/persist is a later contract.
 */
gmr_result_t gmr_collection_plan(const gmr_collection_schema_t *schemas,size_t schema_count,
                                 const gmr_collection_manifest_t *manifest,
                                 gmr_identity_t *out,size_t cap,size_t *written);

/* Stage a NEWER complete manifest against a copy of the active ledger, then
 * construct native-width descriptors from trusted schemas and placements.
 * The active ledger/registry are never modified. The caller serializes management,
 * supplies immutable inputs and separate output storage, and initializes
 * *candidate to NULL. On success it owns the returned ledger (destroy using
 * gmr_ledger_destroy) and descriptor copies in stable handle order.
 * Mapped scalar fields use their native width; TEXT reserves its ledger slot
 * but is not mapped until its wire encoding is agreed. MQTT topics remain
 * unset (transport derives canonical names). A descriptor display label is
 * instance label + " / " + field ID; overlength is rejected, never truncated.
 * Short output buffer returns required count without changing candidate/out.
 * Other failures leave candidate/out/written unchanged. Uses bounded temporary
 * allocations; allocation failure is GMR_CAPACITY. Not ISR-safe.
 * Same revision is rejected: full-manifest equivalence and restoration belong
 * to the persistence/activation owner. This is staging, not authorization,
 * static registry collision preflight, durable commit or live activation.
 */
gmr_result_t gmr_collection_stage(const gmr_collection_schema_t *schemas,size_t schema_count,
                                  const gmr_collection_manifest_t *manifest,
                                  const gmr_ledger_t *active,
                                  gmr_ledger_t **candidate,gmr_descriptor_t *out,
                                  size_t cap,size_t *written);

/* Reconstruct descriptors from a complete manifest and its already allocated
 * ledger, at exactly the same revision. Validate active identities/types and
 * labels without modifying the ledger or registry. No live values restored. */
gmr_result_t gmr_collection_restore(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *manifest,const gmr_ledger_t *ledger,
    gmr_descriptor_t *out,size_t cap,size_t *written);

/* Restore active descriptors followed by inactive ledger identities. Tombstone
 * descriptors use trusted schema policy/type and stable placement, but a
 * placeholder display label; they are reserved only, never active samples.
 * Sizing returns both counts; malformed history is rejected before output.
 * Use gmr_prepare_dynamic_history for atomic restoration. */
gmr_result_t gmr_collection_restore_history(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *manifest,const gmr_ledger_t *ledger,
    gmr_descriptor_t *out,size_t cap,size_t *active_count,size_t *total_count);

/* Validate the full ledger reservation against deployment-configured static,
 * legacy-bank and other reserved spans. Either dimension may be absent (count
 * zero, start zero). All spans must be in bounds and pairwise disjoint within
 * each dimension. This does not inspect the live registry; use
 * gmr_validate_dynamic with the same range and structural revision for that. */
typedef struct {
    gmr_handle_t first_handle;
    uint16_t handle_count;
    uint16_t base_address;
    uint32_t word_count;
} gmr_reserved_range_t;
gmr_result_t gmr_collection_check_reservation(const gmr_ledger_t *ledger,
    size_t registry_capacity,const gmr_reserved_range_t *reserved,size_t count);

#ifdef __cplusplus
}
#endif
#endif
