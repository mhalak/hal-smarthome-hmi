#ifndef SMARTHOME_COMMUNICATION_RTU_H
#define SMARTHOME_COMMUNICATION_RTU_H

/* Modbus RTU server for the HMI's telemetry register bank (private transport).
 *
 * The HMI is the slave. The bank holds telemetry only: a master writing it is
 * delivering measurements, not commanding equipment, and nothing here drives an
 * output. Reads are not supported.
 *
 * Besides the legacy bank, registry-mapped entities can be read (FC03/FC04) and written
 * (FC06/FC16) as whole typed values; see communication_rtu_mapped.h. The bank window is never
 * served by the mapped path, and a mapped entity may not overlap it.
 *
 * Legacy bank layout (offsets relative to rtu_bank_base):
 *   0 sequence_begin   1 heartbeat   2 validity bitmask   3.. signal data
 *   commit_offset: sequence_commit
 * A transaction is one FULL bank refresh: writing register 0 starts it, then every
 * header and data register and finally the commit register must be written, in that
 * order, with the same non-zero sequence number (one FC16 block or several writes). The
 * adapter decodes only a complete, in-order transaction whose sequence is newer than
 * the last one (16-bit serial arithmetic, 0 skipped). Anything else is rejected and the
 * previous values stay as they were. After a source loss the sequence history is
 * dropped, so a restarted producer may begin again at any number, but only a full
 * refresh makes values fresh again. The registry must accept the refresh: when it refuses
 * the batch the frame is answered with exception 4, the sequence does not advance, and the
 * same commit can be sent again.
 */
#include "communication_core.h"
#include "communication_rtu_directory.h"
#include "communication_rtu_mailbox.h"
#include "communication_rtu_mapped.h"
#include "communication_water_rtu.h"

namespace smarthome {
namespace detail {

class RtuBackend {
public:
    /* dir_base < 0: no directory window; capacity is the registry's slot count. mailbox_base < 0 or a null host: no
     * manifest mailbox (#22). */
    void init(const comm_mapping_t *mapping, int32_t dir_base, uint32_t capacity, int32_t mailbox_base = -1,
              const MailboxHost *mailbox_host = nullptr);
    void check_directory(Core &core, comm_diagnostics_t &diag) { directory_.check_layout(core, diag); mailbox_.check_layout(core, diag); }
    MailboxOps &mailbox() { return mailbox_; }
    void telemetry_only() { live_ = true; }
    static bool clock_window_free(gmr_t *registry);
    comm_panel_clock_t panel_clock() const { return clock_; }
    void stop_live();
    size_t on_frame(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint8_t *frame,
                    size_t length, uint8_t *response, size_t capacity);

private:
    bool accept_clock(uint64_t now_ms, const uint16_t *words);
    comm_panel_clock_t clock_{}, candidate_{};
    uint16_t clock_seq_ = 0, candidate_seq_ = 0;
    uint8_t energy_v2(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint16_t *words);
    uint8_t write_registers(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, uint16_t address,
                            const uint16_t *values, int count);
    void try_commit(Core &core, comm_diagnostics_t &diag, uint64_t now_ms);

    const comm_mapping_t *map_ = nullptr;
    uint16_t shadow_[COMM_MAX_BANK_REGS];
    uint64_t written_ = 0, required_ = 0;
    uint16_t last_heartbeat_ = 0, last_commit_ = 0, pending_sequence_ = 0;
    bool pending_commit_ = false;   /* staged, not yet accepted by the registry */
    uint32_t loss_epoch_ = 0;
    bool heartbeat_known_ = false, committed_before_ = false;
    MappedOps mapped_;
    DirectoryOps directory_;
    MailboxOps mailbox_;
    bool live_ = false;
#if HMI_WATER_LIVE
    WaterRtu water_;
#endif
};

uint16_t modbus_crc16(const uint8_t *data, size_t length);

}  // namespace detail
}  // namespace smarthome
#endif
