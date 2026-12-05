#ifndef HMI_GMR_EXPLORER_MODEL_H
#define HMI_GMR_EXPLORER_MODEL_H
#include "gmr_registry.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { GMR_EXPLORER_ROWS=4,GMR_EXPLORER_PAGES=(GMR_MAX_CAPACITY+GMR_EXPLORER_ROWS-1)/GMR_EXPLORER_ROWS };
typedef struct {
    char query[GMR_NAME_CAP];
    bool contains,exact,have_page;
    gmr_handle_t id;
    size_t depth;
    gmr_handle_t cursors[GMR_EXPLORER_PAGES];
    gmr_directory_page_t page;
    gmr_directory_row_t rows[GMR_EXPLORER_ROWS];
} gmr_explorer_t;
/* GUI thread, caller-owned fixed memory. No live pointers into the registry.
 * Search exact first, falling back to substring when there are no exact
 * matches. Explicit contains mode includes all substring matches.
 * #<handle> is an exact ID lookup, still subject to LOCAL read permission.
 * A structural change restarts paging; samples refresh in one coherent page.
 * On error no previous rows remain visible. */
void gmr_explorer_init(gmr_explorer_t *m);
bool gmr_explorer_query(gmr_explorer_t *m,const char *query,bool contains);
gmr_result_t gmr_explorer_refresh(gmr_explorer_t *m,gmr_t *r,uint64_t now);
gmr_result_t gmr_explorer_next(gmr_explorer_t *m,gmr_t *r,uint64_t now);
gmr_result_t gmr_explorer_previous(gmr_explorer_t *m,gmr_t *r,uint64_t now);
const char *gmr_explorer_quality(gmr_quality_t q);
const char *gmr_explorer_type(gmr_type_t t);
void gmr_explorer_value(const gmr_directory_row_t *row,char *out,size_t cap);
#ifdef __cplusplus
}
#endif
#endif
