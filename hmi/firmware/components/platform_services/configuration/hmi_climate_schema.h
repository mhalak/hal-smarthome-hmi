#ifndef HMI_CLIMATE_SCHEMA_H
#define HMI_CLIMATE_SCHEMA_H
#include "gmr_collections.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Single trusted climate contract shared by Heating and VRF. The production
 * and bench variants have identical identities/types but disjoint producer
 * policy. The manifest supplies instances and floor metadata only. */
const gmr_collection_schema_t *hmi_climate_schema(bool bench);
#ifdef __cplusplus
}
#endif
#endif
