#pragma once
#include "cabinet_catalog.h"

/* Bytes remain mapped for the lifetime of the decoded, read-only catalog.
 * Pass an empty destination. An invalid pair leaves the destination empty. */
bool cab_store_load(cab_catalog_t *out,const uint8_t *data,size_t length);
void cab_store_release(cab_catalog_t *catalog);
const cab_catalog_t *cab_store_current(void);
