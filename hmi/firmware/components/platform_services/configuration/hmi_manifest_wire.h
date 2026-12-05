#ifndef HMI_MANIFEST_WIRE_H
#define HMI_MANIFEST_WIRE_H
#include "hmi_gmr_config.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { HMI_MANIFEST_WIRE_MAX = 2048 };
/* Serialized configuration owner only, after external authorization and
 * complete staged transfer. S;<schema>;<version> and I;<id>;<label>[;<key>=<value>]
 * records terminated by LF. Revision is supplied by the transfer envelope.
 * Trusted schemas determine all metadata types. The manager validates the
 * complete desired inventory and performs the durable activation. */
hmi_gmr_config_status_t hmi_manifest_wire_apply(hmi_gmr_config_t *config,
    const gmr_collection_schema_t *schemas, size_t schema_count,
    uint64_t revision, const uint8_t *body, size_t size);
#ifdef __cplusplus
}
#endif
#endif
