#ifndef HMI_GMR_CONFIG_H
#define HMI_GMR_CONFIG_H
#include "gmr_record.h"
#include "hmi_record_store.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct hmi_gmr_config hmi_gmr_config_t;
typedef enum {
    HMI_GMR_CONFIG_OK=0,HMI_GMR_CONFIG_UNCHANGED,HMI_GMR_CONFIG_REJECTED,
    HMI_GMR_CONFIG_STORAGE_OLD,HMI_GMR_CONFIG_RECOVERY_REQUIRED,
    HMI_GMR_CONFIG_NOT_READY,HMI_GMR_CONFIG_CAPACITY /* allocation or bounded resource limit */
} hmi_gmr_config_status_t;
/* Single trusted management owner, serialized calls. Registry, schemas,
 * reserved spans, storage port/context and key strings must outlive manager.
 * The manager owns its dynamic range exclusively; no other membership API
 * or direct storage writer may modify it. Configure complete disjoint static,
 * legacy and other reserved spans before boot. No production defaults.
 * This is a local service, not a remote authorization or commissioning API. */
hmi_gmr_config_t *hmi_gmr_config_create(gmr_t *registry,
    const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_ledger_config_t *range,const gmr_reserved_range_t *reserved,
    size_t reserved_count,const hmi_record_store_t *store);
void hmi_gmr_config_destroy(hmi_gmr_config_t *config);
/* Boot once before producers start. Known absent record reserves an empty
 * dynamic range. Invalid/unreadable/conflicting record latches recovery.
 * Restore complete history and metadata but never persisted live values. */
hmi_gmr_config_status_t hmi_gmr_config_boot(hmi_gmr_config_t *config);
/* Validate a full manifest, allocate only from existing ledger, prepare
 * structural transaction, reconcile exact durable bytes, commit only after
 * verified new state. Verified old aborts; unknown latches recovery until a
 * controlled cold boot with a fresh registry. Same revision requires exact
 * canonical record equivalence; lower revision is rejected.
 * Input remains immutable during this synchronous call. No actuator command. */
hmi_gmr_config_status_t hmi_gmr_config_apply(hmi_gmr_config_t *config,
    const gmr_collection_manifest_t *manifest);
/* Management-owner-only accessors; use copied query from other tasks. */
uint64_t hmi_gmr_config_revision(const hmi_gmr_config_t *config);
/* Borrowed active manifest; NULL before first successful manifest. Valid
 * until next successful apply/destroy; only serialized management may use it.
 * A later public query must copy metadata under its own lifecycle fence. */
const gmr_collection_manifest_t *hmi_gmr_config_manifest(const hmi_gmr_config_t *config);
/* Bounded metadata-only query for application consumers. Copies owned rows;
 * no pointers into the mutable manager. The caller must keep the manager
 * alive and use a separate output buffer per reader. No storage I/O.
 * Initial page uses offset=0, expected=NULL. Subsequent requests must use
 * the same schema and both revisions from the previous page. If the
 * manifest or registry structure changed, return CONFLICT without modifying
 * outputs; restart at offset 0. Use registry_revision to fence subsequent
 * GMR sample reads; sample values are not copied by this metadata query.
 * The last confirmed configuration stays queryable during an apply or
 * recovery-required state. Health is a separate management diagnostic.
 * Before successful boot returns CONFLICT. Known-empty collection returns
 * OK with zero rows. Capacity is 1..HMI_COLLECTION_PAGE_MAX.
 */
enum { HMI_COLLECTION_PAGE_MAX=4 };
typedef struct {
    char id[GMR_COLLECTION_ID_CAP],label[GMR_DISPLAY_CAP];
    size_t metadata_count;
    gmr_collection_meta_t metadata[GMR_COLLECTION_MAX_METADATA];
} hmi_collection_row_t;
typedef struct {
    uint64_t manifest_revision,registry_revision;
    uint32_t schema_version;
    size_t written,total,next_offset;
    bool has_more;
} hmi_collection_page_t;
gmr_result_t hmi_gmr_config_query(hmi_gmr_config_t *config,const char *schema_id,
    size_t offset,const hmi_collection_page_t *expected,
    hmi_collection_row_t *out,size_t cap,hmi_collection_page_t *page);
#ifdef __cplusplus
}
#endif
#endif
