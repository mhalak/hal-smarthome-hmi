#ifndef SMARTHOME_COMMUNICATION_RTU_MAPPED_H
#define SMARTHOME_COMMUNICATION_RTU_MAPPED_H

/* Registry-mapped Modbus operations (#54 B2): FC03/FC04 reads and FC06/FC16 writes of whole,
 * typed values addressed through the registry's physical metadata, outside the legacy bank.
 * Private to the communication layer.
 *
 *  - A request must cover whole values: it starts at the first word of an entity and ends at
 *    the last word of one. Unmapped, partial, not readable/writable by the transport, or an
 *    entity the legacy bank feeds: exception 2 (counted). Not exactly representable or out of
 *    range: exception 3. A read of any entity that is not valid, or that cannot be encoded:
 *    exception 4 (never a plausible zero). The directory changed under the operation: exception 6.
 *  - Lookups, descriptors and the operation are fenced by the structural revision, checked by
 *    the registry under the same lock as the operation (gmr_*_batch_fenced).
 *  - Writes are validated completely first and applied as one atomic batch. Only entities whose
 *    write mask contains the transport can be written, so no equipment command register exists.
 *  - Working storage lives here (the adapter is heap allocated), not on the caller's small stack.
 */
#include "communication_core.h"

namespace smarthome {
namespace detail {

size_t modbus_seal(uint8_t *buf, size_t n);
size_t modbus_exception(uint8_t *buf, uint8_t slave, uint8_t fc, uint8_t code, comm_diagnostics_t &diag);

enum { COMM_MAPPED_MAX_ENTITIES = 16, COMM_MAPPED_MAX_WORDS = 125 };

class MappedOps {
public:
    /* read returns the response length (data or an exception). write returns 0 on success (the
     * caller echoes the request) or the length of an exception. The caller guarantees cap >= 8. */
    size_t read(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc,
                uint16_t address, uint16_t count, uint8_t *resp, size_t cap);
    size_t write(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint8_t slave, uint8_t fc,
                 uint16_t address, const uint16_t *values, uint16_t count, uint8_t *resp, size_t cap);

private:
    struct Span {
        gmr_handle_t handle;
        uint16_t address, words;
        gmr_descriptor_t desc;
    };
    /* Resolves [address, address+count) into whole entities. Returns 0 on success, otherwise the
     * Modbus exception code to answer. */
    uint8_t resolve(Core &core, comm_diagnostics_t &diag, gmr_access_t access, uint16_t address,
                    uint16_t count, uint64_t *revision);

    Span spans_[COMM_MAPPED_MAX_ENTITIES];
    int span_count_ = 0;
    gmr_handle_t handles_[COMM_MAPPED_MAX_ENTITIES];
    gmr_sample_t samples_[COMM_MAPPED_MAX_ENTITIES];
    gmr_update_t updates_[COMM_MAPPED_MAX_ENTITIES];
};

}  // namespace detail
}  // namespace smarthome
#endif
