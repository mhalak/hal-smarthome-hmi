#ifndef SMARTHOME_GMR_LEDGER_H
#define SMARTHOME_GMR_LEDGER_H
#include "gmr.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Independent address-planning ledger. A single management task owns the
 * instance. No live values, dashboard or wire access. The caller reserves a
 * disjoint handle and physical word range; these are not production defaults.
 * A full manifest lists stable canonical field identities, not display labels.
 * Each ever-seen identity keeps its slot, including inactive tombstones. */
enum { GMR_LEDGER_VERSION=1,GMR_LEDGER_TEXT_WORDS=1+(GMR_TEXT_CAP+1)/2 };
typedef struct {
    gmr_handle_t first_handle;
    uint16_t slots,base_address,stride_words;
} gmr_ledger_config_t;
typedef struct { char name[GMR_NAME_CAP];gmr_type_t type; } gmr_identity_t;
typedef struct {
    gmr_identity_t identity;
    bool active;
    gmr_handle_t handle;
    uint32_t name_index,value_index;
    uint16_t address,words;
} gmr_placement_t;
typedef struct gmr_ledger gmr_ledger_t;

gmr_ledger_t *gmr_ledger_create(const gmr_ledger_config_t *config);
void gmr_ledger_destroy(gmr_ledger_t *ledger);
uint64_t gmr_ledger_revision(const gmr_ledger_t *ledger);
/* Copy the complete reserved interval, including unused and tombstone slots. */
gmr_result_t gmr_ledger_get_range(const gmr_ledger_t *ledger,gmr_dynamic_range_t *out);
/* Revision must be nonzero. Same revision requires identical membership;
 * newer revision replaces the active set atomically. Names/types immutable,
 * labels belong in the future collection manifest. Removed slots are never
 * reassigned to another identity. Failed apply leaves the ledger unchanged. */
gmr_result_t gmr_ledger_apply(gmr_ledger_t *ledger,uint64_t revision,
                             const gmr_identity_t *items,size_t count);
gmr_result_t gmr_ledger_find(const gmr_ledger_t *ledger,const char *name,gmr_placement_t *out);
/* Enumerate ever-allocated entries in slot order, including tombstones. */
size_t gmr_ledger_used(const gmr_ledger_t *ledger);
gmr_result_t gmr_ledger_at(const gmr_ledger_t *ledger,size_t slot,gmr_placement_t *out);
/* Canonical, endian-independent v1 binary snapshot including CRC32.
 * Encode/decode are for persistent storage; CRC detects corruption, not
 * authentication. Caller must transactionally commit and activate the ledger
 * together with its matching manifest; no NVS or remote writes in this layer. */
size_t gmr_ledger_encoded_size(const gmr_ledger_t *ledger);
gmr_result_t gmr_ledger_encode(const gmr_ledger_t *ledger,uint8_t *out,size_t cap,size_t *written);
gmr_ledger_t *gmr_ledger_decode(const uint8_t *bytes,size_t size,gmr_result_t *result);

#ifdef __cplusplus
}
#endif
#endif
