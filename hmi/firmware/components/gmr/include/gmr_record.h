#ifndef SMARTHOME_GMR_RECORD_H
#define SMARTHOME_GMR_RECORD_H
#include "gmr_collections.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { GMR_RECORD_VERSION=1,GMR_RECORD_MAX_BYTES=65536 };
typedef struct gmr_record gmr_record_t;
/* Canonical, bounded manifest+ledger record. CRC protects accidental
 * corruption, not authenticity. A size query uses NULL/0. Inputs immutable
 * for duration; no live data, credentials, I/O or activation. */
gmr_result_t gmr_record_encode(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *manifest,const gmr_ledger_t *ledger,
    uint8_t *out,size_t cap,size_t *written);
/* Returns an owning immutable snapshot, validated against trusted schemas and
 * matching ledger. Borrowed manifest/ledger pointers remain valid until destroy.
 * Caller still checks configured reservation and registry before activation. */
gmr_record_t *gmr_record_decode(const gmr_collection_schema_t *schemas,size_t schema_count,
    const uint8_t *bytes,size_t size,gmr_result_t *result);
void gmr_record_destroy(gmr_record_t *record);
const gmr_collection_manifest_t *gmr_record_manifest(const gmr_record_t *record);
const gmr_ledger_t *gmr_record_ledger(const gmr_record_t *record);
gmr_result_t gmr_record_descriptors(const gmr_record_t *record,
    const gmr_collection_schema_t *schemas,size_t schema_count,
    gmr_descriptor_t *out,size_t cap,size_t *written);
#ifdef __cplusplus
}
#endif
#endif
