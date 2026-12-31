#ifndef SMARTHOME_COMMUNICATION_CORE_H
#define SMARTHOME_COMMUNICATION_CORE_H

/* Transport independent part of the adapter: canonical value decoding, the signal
 * store and freshness rules. Private to the communication layer. */
#include "communication_types.h"

namespace smarthome {
namespace detail {

comm_error_t validate_config(const comm_config_t &config, bool live_mqtt = false);
/* raw is the integer exactly as the mapping defines it (canonical = raw / 10^decimals).
 * Both transports funnel through this so identical input gives identical bits. */
comm_signal_state_t decode_raw(const comm_signal_def_t &def, int64_t raw, double *value);

/* The adapter keeps NO values. A slot only remembers whether this adapter wrote the entity
 * since start (so that source loss can mark it stale) and what is staged for the next write. */
struct Slot {
    bool has;                    /* this adapter wrote the entity since start */
    bool staged;                 /* a report waits for flush() */
    comm_signal_state_t staged_state;
    double staged_value;
    /* A report that arrived while the source was not proven alive: the registry shows the
     * entity stale, and the report is applied (with its own receive time) when the next
     * heartbeat proves the source alive. It is nobody's reading and is dropped on loss. */
    bool held;
    comm_signal_state_t held_state;
    double held_value;
    uint64_t held_ms;
};

/* An entity a backend feeds outside the signal mapping (the consumer list of the energy update,
 * #104). Written in the same batch as the mapped signals, stale with them on loss and stop. */
struct Extra {
    gmr_handle_t handle;
    gmr_type_t type;
    bool has;                    /* this adapter wrote the entity since start */
    bool staged;
    gmr_quality_t staged_quality;
    gmr_value_t staged_value;
};
constexpr int kMaxExtras = 16;

/* Energy RTU v2 is opt-in. Unlike a legacy bank, it is always one FC16. */
enum { kEnergyV2Base = 1000, kEnergyV2Words = 122, kEnergyV2Commit = kEnergyV2Words - 1 };

class Core {
public:
    /* Binds every mapped signal to its registry entity by canonical name and checks the
     * descriptor is compatible, then marks every bound entity missing: a started adapter has no data
     * until its source proves alive. COMM_OK, or COMM_ERR_GMR (nothing is then kept). */
    comm_error_t reset(const comm_mapping_t *mapping, uint32_t heartbeat_timeout_ms, gmr_t *registry,
                       uint64_t now_ms);
    void release();
    /* Marks everything this adapter wrote stale (fail closed, also when the batch is refused),
     * then releases. False if some entity could not be invalidated. */
    bool shutdown(uint64_t now_ms);
    bool configured() const { return mapping_ != nullptr; }
    uint8_t count() const { return count_; }
    gmr_t *registry() const { return registry_; }
    /* True if this entity is one of the bound mapping signals (fed by the legacy path). */
    bool owns(gmr_handle_t handle) const;
    /* Entities written through registry-mapped Modbus writes: they go stale with the source
     * and on stop, like the bound ones. At most GMR_MAX_CAPACITY handles. */
    void note_mapped_written(gmr_handle_t handle);
    void note_failure(int32_t gmr_result);
    /* A heartbeat proved the source alive in the current session (cleared by loss, expiry and stop). */
    bool source_alive() const { return alive_; }
    const comm_signal_def_t &def(int i) const { return mapping_->signals[i]; }

    /* Binds extra entities after reset(): each must exist and have the given type. All or nothing;
     * every bound entity is marked missing. False (nothing bound) otherwise. */
    bool bind_extras(const gmr_handle_t *handles, const gmr_type_t *types, size_t count, uint64_t now_ms);
    size_t extra_count() const { return extra_count_; }
    /* Stages extra entity i for the next flush(); a non-valid quality carries no value. */
    void report_extra(size_t i, gmr_quality_t quality, const gmr_value_t *value);
    /* Stages a report; nothing reaches the registry until flush(). A whole bank refresh is
     * staged completely and written as ONE atomic batch. */
    void report(int index, comm_signal_state_t reported, double value, uint64_t now_ms);   /* staged */
    /* Writes everything staged (and any held report a heartbeat released) as ONE registry batch.
     * False when the registry refused it: nothing changed there, staged reports are dropped, held
     * ones are kept, and the failure is counted. */
    bool flush(uint64_t now_ms, bool commit_heartbeat = false);
    /* A heartbeat that proved the source is alive. */
    void heartbeat(uint64_t now_ms);
    /* The source or its session is gone: nothing reported so far is fresh any more. */
    void lose_source(uint64_t now_ms);
    void snapshot(uint64_t now_ms, comm_live_data_t *out);
    uint32_t heartbeat_age(uint64_t now_ms) const;
    /* Applies heartbeat expiry. Called before every input and every snapshot, so a late
     * heartbeat can never reset the timer before the outage was noticed. */
    void expire(uint64_t now_ms);
    /* Increments on every source loss; backends use it to drop per-session state. */
    uint32_t loss_epoch() const { return loss_epoch_; }

private:
    const comm_mapping_t *mapping_ = nullptr;
    uint8_t count_ = 0;
    uint32_t timeout_ms_ = 0;
    bool heartbeat_seen_ = false, alive_ = false;
    uint64_t last_heartbeat_ms_ = 0;
    uint32_t loss_epoch_ = 0;
    gmr_t *registry_ = nullptr;
    gmr_handle_t handles_[COMM_MAX_SIGNALS] = {};
    Slot slots_[COMM_MAX_SIGNALS];
    uint64_t mapped_written_[GMR_MAX_CAPACITY / 64] = {};   /* bit (handle-1) */
    bool loss_pending_ = false;    /* an invalidation was refused and is retried */
    Extra extras_[kMaxExtras] = {};
    size_t extra_count_ = 0;
    /* One registry batch (flush, invalidate, bind): about 3 KB, kept here (the adapter is heap
     * allocated) instead of on the stack of the MQTT client task. Calls are serialized by the adapter. */
    gmr_update_t batch_[COMM_MAX_SIGNALS + kMaxExtras];
    uint32_t write_failures_ = 0;
    int32_t last_result_ = 0;

public:
    uint32_t write_failures() const { return write_failures_; }
    int32_t last_result() const { return last_result_; }

private:
    bool write(const gmr_update_t *updates, size_t count);
    bool invalidate(uint64_t now_ms);
    bool write_stale(gmr_update_t *updates, size_t count, uint64_t now_ms);
};

}  // namespace detail
}  // namespace smarthome
#endif
