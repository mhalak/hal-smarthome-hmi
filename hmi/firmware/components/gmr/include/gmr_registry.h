#ifndef SMARTHOME_GMR_REGISTRY_H
#define SMARTHOME_GMR_REGISTRY_H
#include "gmr_types.h"

#ifdef __cplusplus
extern "C" {
#endif

gmr_result_t gmr_versions(gmr_t *r,gmr_versions_t *out);
gmr_result_t gmr_find(gmr_t *r,gmr_actor_t actor,const char *name,gmr_handle_t *out);
gmr_result_t gmr_describe(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,gmr_descriptor_t *out);
/* Search in slot order by canonical/display name/group, ASCII case-insensitive.
 * Empty prefix/substring enumerates. Continue with last returned handle. */
gmr_result_t gmr_search(gmr_t *r,gmr_actor_t actor,const char *query,gmr_match_t mode,
                        gmr_handle_t after,gmr_handle_t *out,size_t cap,size_t *written);

/* Bounded directory snapshot, usable from application and transport readers.
 * Each row's descriptor and effective sample are copied under the same lock.
 * No allocation or callbacks; logical indices are not physical addresses.
 * Only entities readable by actor are returned. Missing samples have no age.
 * Search matches canonical/display name/group in ascending stable handle order.
 * Initial request may omit expected_revision (after=0); continuation requires
 * the previous revision and the same query/mode/actor. A changed directory
 * returns CONFLICT without modifying output. Generation is per page, not a
 * promise of simultaneous values across multiple pages.
 * Caller owns nonoverlapping output storage, 1..GMR_DIRECTORY_PAGE_MAX rows.
 * On success next_after is last returned handle (or input cursor if empty).
 * total_matches includes all readable matches, not just remaining entries. */
enum { GMR_DIRECTORY_PAGE_MAX=8 };
typedef struct {
    gmr_descriptor_t descriptor;
    gmr_sample_t sample;
    uint32_t name_index,value_index;
    bool age_known;
    uint64_t age_ms;
} gmr_directory_row_t;
typedef struct {
    uint64_t revision,generation;
    size_t written,total_matches;
    gmr_handle_t next_after;
    bool has_more;
} gmr_directory_page_t;
gmr_result_t gmr_directory_page(gmr_t *r,gmr_actor_t actor,const char *query,gmr_match_t mode,
    gmr_handle_t after,const uint64_t *expected_revision,uint64_t now_ms,
    gmr_directory_row_t *out,size_t cap,gmr_directory_page_t *page);

/* Physical lookup: the mapped entity whose word span contains `address` (0-based). The word
 * offset inside the value is returned, so the caller can insist on whole values (offset 0 and
 * the full width) and reject partial access. Access is checked per operation: READ needs the
 * actor in read_mask, WRITE in write_mask (otherwise GMR_DENIED). Unmapped addresses are
 * GMR_NOT_FOUND; an unmapped entity is never found.
 *
 * `descriptor` (optional) receives a copy of the entity's descriptor, taken under the same lock
 * as the lookup and only after the operation's access check passed. This is the operation-scoped
 * way to obtain type, width, scaling and word order: it exposes nothing the actor may not use
 * for that operation (a write-only entity yields its descriptor to its writer), while the
 * generic gmr_describe stays read-gated. On any error every output is left untouched.
 *
 * Revision: `revision` (optional) is the structural revision at lookup. A directory change
 * between a lookup and the operation that uses it cannot be detected by comparing against
 * gmr_versions() first (that is check-then-act). Every multi-step operation (all lookups and
 * descriptors) must therefore keep ONE revision, require all lookups to report the same one,
 * and pass it to gmr_read_batch_fenced / gmr_write_batch_fenced, which compare it under the
 * same lock as the read or write. */
gmr_result_t gmr_find_by_modbus(gmr_t *r,gmr_actor_t actor,gmr_access_t access,uint16_t address,
                                gmr_handle_t *out,uint16_t *word_offset,uint64_t *revision,
                                gmr_descriptor_t *descriptor);

#ifdef __cplusplus
}
#endif
#endif
