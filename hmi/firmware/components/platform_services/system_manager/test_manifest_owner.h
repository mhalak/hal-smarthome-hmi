#ifndef HMI_TEST_MANIFEST_OWNER_H
#define HMI_TEST_MANIFEST_OWNER_H
#include "communication_types.h"
#include "hmi_gmr_config.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Isolated hardware integration only; one serialized writer. Storage and
 * this context must outlive the configuration and all readers. */
typedef struct {
    hmi_gmr_config_t *config;
    gmr_reserved_range_t reserved[4];
} test_manifest_owner_t;
bool test_manifest_owner_boot(test_manifest_owner_t *owner, gmr_t *registry,
    uint16_t static_handles, const gmr_ledger_config_t *range,
    const comm_span_t *spans, size_t count, const hmi_record_store_t *store);
hmi_gmr_config_status_t test_manifest_owner_apply(test_manifest_owner_t *owner,
    uint64_t revision, const uint8_t *data, size_t length);
#ifdef __cplusplus
}
#endif
#endif
