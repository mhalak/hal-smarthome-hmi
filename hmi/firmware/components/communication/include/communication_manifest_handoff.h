#ifndef SMARTHOME_COMMUNICATION_MANIFEST_HANDOFF_H
#define SMARTHOME_COMMUNICATION_MANIFEST_HANDOFF_H
/* Public hand-off contract of staged manifest delivery (#71). Communication frames and delivers OPAQUE bytes; the
 * configuration owner decodes and activates them. This header names no configuration type, so communication has no
 * dependency on configuration: the composition root wires the two (#53/#73) through exactly these structs.
 *
 * Authority. Nothing is enabled by default. The composition root injects a ManifestAuthority; without one the
 * management topics are not claimed at all (no reply, no state). The adapter never authenticates anyone itself:
 *   principal(ctx, transport) is asked for EVERY request and returns the nonzero authenticated principal of that
 *   ingress, or 0 when the ingress is not authenticated (refused as "unauthorized"). A session id, a CRC or a topic is
 *   never a principal. authorize(ctx, op, principal) is asked at every step; false refuses it.
 *
 * Hand-off. After a manifest is committed, the owner calls CommunicationAdapter::claim_manifest(), activates the
 * bytes (outside every transport lock and off the GUI thread), then calls finish_manifest() with the outcome. While a
 * claim is open every transport request is answered "busy". "applied" is sent only from finish_manifest(status 0), to
 * the principal and connection that delivered it. The job points into staging memory owned by the adapter: it is valid
 * only until finish_manifest() and must not be kept.
 */
#include <stddef.h>
#include <stdint.h>

#include "communication_types.h"

namespace smarthome {

enum class ManifestOp { BEGIN = 0, CHUNK, COMMIT, ABORT, APPLY };

struct ManifestAuthority {
    uint32_t (*principal)(void *ctx, comm_transport_t transport);
    bool (*authorize)(void *ctx, ManifestOp op, uint32_t principal);
    void *ctx;
};

struct ManifestJob {
    const uint8_t *data = nullptr;
    size_t length = 0;
    uint64_t revision = 0;
    uint32_t session = 0;
    uint32_t principal = 0;
    uint32_t token = 0;      /* identifies this claim; a stale job cannot finish a later claim */
    uint32_t fence = 0;      /* the ingress connection this manifest arrived on (adapter-owned, do not modify) */
};

}  // namespace smarthome
#endif
