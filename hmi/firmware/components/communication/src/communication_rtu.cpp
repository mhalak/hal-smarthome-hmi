#include "communication_rtu.h"
#include "communication_energy_slots.h"
#include "gmr_cabinet.h"

#include <string.h>

namespace smarthome {
namespace detail {
namespace {
enum { kFcReadHolding = 3, kFcReadInput = 4, kFcWriteSingle = 6, kFcWriteMultiple = 16 };
enum { kIllegalFunction = 1, kIllegalAddress = 2, kIllegalValue = 3, kServerFailure = 4 };
enum { kMaxWriteRegs = COMM_MAX_BANK_REGS };
enum { kClockBase = 100, kClockWords = 8 };

uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

int64_t raw_value(const comm_signal_def_t &d, const uint16_t *words)
{
    const uint16_t w0 = words[d.reg_offset];
    if (d.type != COMM_SIGNAL_S32 && d.type != COMM_SIGNAL_U32)
        return d.type == COMM_SIGNAL_S16 ? (int64_t)(int16_t)w0 : (int64_t)w0;
    const uint16_t w1 = words[d.reg_offset + 1];
    const uint32_t u = d.word_order == COMM_WORD_HIGH_FIRST ? ((uint32_t)w0 << 16) | w1
                                                             : ((uint32_t)w1 << 16) | w0;
    return d.type == COMM_SIGNAL_S32 ? (int64_t)(int32_t)u : (int64_t)u;
}

/* The eight high nibbles precede the eight name/low-word pairs. Validate
 * all slots before staging anything, including padding in unused slots. */
bool decode_consumers(const uint16_t *words, int count, energy_update_consumer_t *items)
{
    static_assert(ENERGY_UPDATE_MAX_CONSUMERS == 8 && ENERGY_UPDATE_NAME_MAX == 20,
                  "Energy RTU v2 has eight fixed 20-byte names");
    for (int k = 0; k < ENERGY_UPDATE_MAX_CONSUMERS; ++k) {
        const uint16_t *slot = words + 33 + 11 * k;
        const uint32_t high = (words[31 + k / 4] >> (12 - 4 * (k % 4))) & 15;
        const uint32_t watts = (high << 16) | slot[10];
        auto &item = items[k];
        bool padding = false;
        for (int i = 0; i < ENERGY_UPDATE_NAME_MAX; ++i) {
            const uint8_t ch = (uint8_t)(slot[i / 2] >> (i % 2 ? 0 : 8));
            if (!ch) padding = true;
            else if (padding || ch < 32 || ch > 126) return false;
            item.name[i] = (char)ch;
        }
        item.name[ENERGY_UPDATE_NAME_MAX] = 0;
        if (k >= count) {
            if (item.name[0] || watts) return false;
            continue;
        }
        if (!item.name[0]) return false;
        for (int j = 0; j < k; ++j) if (!strcmp(item.name, items[j].name)) return false;
        if (watts <= 1000000) item.power = {ENERGY_UPDATE_VALID, (double)watts};
        else if (watts == 0xFFFFF) item.power.state = ENERGY_UPDATE_MISSING;
        else if (watts == 0xFFFFE) item.power.state = ENERGY_UPDATE_INVALID;
        else return false;
    }
    return true;
}

size_t seal(uint8_t *buf, size_t n) { return modbus_seal(buf, n); }

size_t exception(uint8_t *buf, uint8_t slave, uint8_t fc, uint8_t code, comm_diagnostics_t &diag)
{
    return modbus_exception(buf, slave, fc, code, diag);
}
}  // namespace

uint16_t modbus_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
    return crc;
}

void RtuBackend::stop_live()
{
    clock_ = candidate_ = {};
    clock_seq_ = candidate_seq_ = 0;
#if HMI_WATER_LIVE
    if (live_) gmr_water_disconnect();
    water_ = {};
#endif
    live_ = false;
}

bool RtuBackend::clock_window_free(gmr_t *registry)
{
    for (uint16_t address = kClockBase; address < kClockBase + kClockWords; ++address) {
        gmr_handle_t handle;
        uint16_t offset;
        if (gmr_find_by_modbus(registry, GMR_SYSTEM, GMR_ACCESS_READ, address, &handle,
                               &offset, nullptr, nullptr) != GMR_NOT_FOUND)
            return false;
    }
    return true;
}

bool RtuBackend::accept_clock(uint64_t now_ms, const uint16_t *w)
{
    constexpr int64_t tolerance_ms = 2000;
    constexpr uint64_t restart_ms = 90000;
    const uint16_t seq = w[1];
    if (w[0] != 1 || !seq || w[2] != 1 || w[5] > 999 || w[6] > 2000 || w[7] != seq) return false;
    const uint32_t seconds = ((uint32_t)w[3] << 16) | w[4];
    const int64_t utc = (int64_t)seconds * 1000 + w[5] + w[6];
    if (seconds < 1704067200u || utc >= 4102444800000LL) return false; // 2024..2099 UTC
    comm_panel_clock_t next{now_ms, utc, 0};
    if (clock_seq_) {
        const int64_t expected = comm_panel_utc_ms(clock_, now_ms);
        if (!expected || utc <= clock_.utc_ms) return false;
        const auto newer = [seq](uint16_t prev) { return seq != prev && (uint16_t)(seq - prev) < 0x8000; };
        if (now_ms - clock_.received_ms < restart_ms && !newer(clock_seq_)) return false;
        const int64_t delta = utc - expected;
        if (delta < -tolerance_ms || delta > tolerance_ms) {
            // A large step needs two independent, consistent samples. An isolated
            // jump leaves the visible clock running from its previous anchor.
            const int64_t prediction = comm_panel_utc_ms(candidate_, now_ms);
            const bool recent = prediction && now_ms - candidate_.received_ms <= restart_ms;
            if (recent && (!newer(candidate_seq_) || now_ms - candidate_.received_ms < 1000))
                return false;
            const int64_t difference = utc - prediction;
            if (!recent || utc <= candidate_.utc_ms ||
                difference < -tolerance_ms || difference > tolerance_ms) {
                candidate_ = next;
                candidate_seq_ = seq;
                return false;
            }
        } else if (delta < 0) {
            next.hold_ms = (uint16_t)-delta;
        }
    }
    clock_ = next;
    clock_seq_ = seq;
    candidate_ = {};
    return true;
}

void RtuBackend::init(const comm_mapping_t *mapping, int32_t dir_base, uint32_t capacity, int32_t mailbox_base,
                      const MailboxHost *mailbox_host)
{
    map_ = mapping;
    directory_.init(dir_base, capacity);
    mailbox_.init(mailbox_base, mailbox_host);
    memset(shadow_, 0, sizeof shadow_);
    written_ = 0;
    last_heartbeat_ = last_commit_ = 0;
    loss_epoch_ = 0;
    heartbeat_known_ = committed_before_ = pending_commit_ = false;
    if (mapping->rtu_commit_offset == kEnergyV2Commit) return;
    /* Registers every transaction must write (the heartbeat register is separate). */
    required_ = (1ull << 0) | (1ull << 2) | (1ull << mapping->rtu_commit_offset);
    for (int i = 0; i < mapping->signal_count; i++) {
        const comm_signal_def_t &s = mapping->signals[i];
        required_ |= 1ull << s.reg_offset;
        if (s.type == COMM_SIGNAL_S32 || s.type == COMM_SIGNAL_U32) required_ |= 1ull << (s.reg_offset + 1);
    }
}

void RtuBackend::try_commit(Core &core, comm_diagnostics_t &diag, uint64_t now_ms)
{
    const uint16_t begin = shadow_[0], commit = shadow_[map_->rtu_commit_offset];
    if (begin == 0 || begin != commit || (written_ & required_) != required_) {
        diag.rtu_incoherent_commits++;
        diag.updates_rejected++;
        return;
    }
    if (committed_before_) {
        const int16_t ahead = (int16_t)(uint16_t)(commit - last_commit_);
        if (ahead == 0) { diag.rtu_duplicate_commits++; return; }
        if (ahead < 0) { diag.rtu_old_sequences++; diag.updates_rejected++; return; }
    }
    for (int i = 0; i < core.count(); i++) {
        const comm_signal_def_t &d = core.def(i);
        if (!(shadow_[2] & (1u << d.validity_bit))) { core.report(i, COMM_STATE_MISSING, 0.0, now_ms); continue; }
        double v;
        const comm_signal_state_t st = decode_raw(d, raw_value(d, shadow_), &v);
        core.report(i, st, v, now_ms);
    }
    /* The sequence advances only after the registry accepted the batch (see on_frame). */
    pending_commit_ = true;
    pending_sequence_ = commit;
}

uint8_t RtuBackend::energy_v2(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint16_t *w)
{
    const uint16_t seq = w[0], valid = w[2], invalid = w[29];
    if (!seq || seq != w[kEnergyV2Commit] || (valid & invalid) || ((valid | invalid) & 0x8000) ||
        (w[30] & 0xFF00) != 0xE200) return kIllegalValue;
    if (committed_before_ && (int16_t)(uint16_t)(seq - last_commit_) <= 0) {
        if (seq == last_commit_) diag.rtu_duplicate_commits++;
        else diag.rtu_old_sequences++;
        return kIllegalValue;
    }
    const bool heartbeat = !heartbeat_known_ || last_heartbeat_ != w[1];
    if (!heartbeat && !core.source_alive()) return kIllegalValue;
    const int code = w[30] & 0xFF;
    if (code > ENERGY_UPDATE_MAX_CONSUMERS && code < 0xFE) return kIllegalValue;
    const int count = code >= 0xFE ? 0 : code;
    energy_update_consumer_t items[ENERGY_UPDATE_MAX_CONSUMERS] = {};
    if (!decode_consumers(w, count, items)) return kIllegalValue;
    double values[ENERGY_UPDATE_FIELD_COUNT] = {};
    for (int i = 0; i < core.count(); ++i) {
        const auto &d = core.def(i);
        const int64_t raw = raw_value(d, w);
        if (valid & (1u << d.validity_bit)) {
            if (decode_raw(d, raw, &values[i]) != COMM_STATE_VALID) return kIllegalValue;
        } else if (raw != 0) return kIllegalValue;
    }
    for (int i = 0; i < core.count(); ++i) {
        const unsigned bit = 1u << core.def(i).validity_bit;
        core.report(i, valid & bit ? COMM_STATE_VALID : invalid & bit ? COMM_STATE_INVALID : COMM_STATE_MISSING,
                    values[i], now_ms);
    }
    stage_energy_consumers(core, code == 0xFE ? ENERGY_UPDATE_MISSING :
                            code == 0xFF ? ENERGY_UPDATE_INVALID : ENERGY_UPDATE_VALID, count, items);
    if (!core.flush(now_ms, heartbeat)) return kServerFailure;
    if (heartbeat) diag.heartbeats++;
    else diag.heartbeat_repeats++;
    heartbeat_known_ = committed_before_ = true;
    last_heartbeat_ = w[1];
    last_commit_ = seq;
    diag.updates_accepted++;
    return 0;
}

uint8_t RtuBackend::write_registers(Core &core, comm_diagnostics_t &diag, uint64_t now_ms,
                                    uint16_t address, const uint16_t *values, int count)
{
    const int base = map_->rtu_bank_base, last = map_->rtu_commit_offset;
    const int first = (int)address - base;
    if (first <= 0 && 0 < first + count) written_ = 0;   /* a write of register 0 opens a new transaction */
    for (int i = 0; i < count; i++) {
        shadow_[first + i] = values[i];
        written_ |= 1ull << (first + i);
    }
    if (first <= 1 && 1 < first + count) {
        const uint16_t hb = shadow_[1];
        if (!heartbeat_known_ || hb != last_heartbeat_) {
            heartbeat_known_ = true;
            last_heartbeat_ = hb;
            core.heartbeat(now_ms);
            diag.heartbeats++;
        } else {
            diag.heartbeat_repeats++;
        }
    }
    if (first <= last && last < first + count) try_commit(core, diag, now_ms);
    return 0;
}

size_t RtuBackend::on_frame(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint8_t *f,
                            size_t n, uint8_t *resp, size_t cap)
{
    if (!f || n < 4) { diag.rtu_bad_frames++; return 0; }
    const uint16_t crc = (uint16_t)(f[n - 2] | (f[n - 1] << 8));
    if (modbus_crc16(f, n - 2) != crc) { diag.rtu_crc_errors++; return 0; }
    const uint8_t slave = f[0], fc = f[1];
    if (slave == 0) return 0;                       /* broadcast is never answered or applied */
    if (slave != map_->rtu_slave_address) { diag.rtu_other_slave++; return 0; }
    if (!resp || cap < 8) { diag.rtu_bad_frames++; return 0; } /* cannot answer, so do not apply */
    if (loss_epoch_ != core.loss_epoch()) {          /* new session after a loss: forget sequence history */
        loss_epoch_ = core.loss_epoch();
        committed_before_ = false;
        written_ = 0;
    }

    const int window_first = map_->rtu_bank_base, window_last = map_->rtu_bank_base + map_->rtu_commit_offset;
    const bool v2 = map_->rtu_commit_offset == kEnergyV2Commit;
    uint16_t values[kEnergyV2Words];
    uint16_t address, count;
    if (fc == kFcReadHolding || fc == kFcReadInput) {
        if (n != 8) { diag.rtu_bad_frames++; return 0; }
        address = be16(f + 2); count = be16(f + 4);
        if (count >= 1 && (int)address <= window_last && (int)address + count - 1 >= window_first) {
            diag.rtu_access_denied++;                       /* the bank holds no readable values */
            return exception(resp, slave, fc, kIllegalAddress, diag);
        }
        diag.rtu_frames_ok++;
        if(address>=GMR_CABINET_VIEW && address<GMR_CABINET_FEEDBACK+GMR_CABINET_WORDS &&
           gmr_cabinet_bound(core.registry())){
            if(fc!=kFcReadHolding || address!=GMR_CABINET_VIEW || (count!=2 && count!=GMR_CABINET_WORDS)){
                diag.rtu_access_denied++;
                return exception(resp,slave,fc,kIllegalAddress,diag);
            }
            if(cap<5u+2u*count)return 0;
            if(!gmr_cabinet_view(core.registry(),values))return exception(resp,slave,fc,kServerFailure,diag);
            resp[0]=slave;resp[1]=fc;resp[2]=uint8_t(2*count);
            for(unsigned i=0;i<count;++i){
                resp[3+2*i]=uint8_t(values[i]>>8);
                resp[4+2*i]=uint8_t(values[i]);
            }
            diag.rtu_mapped_reads++;
            return seal(resp,3u+2u*count);
        }
        if (live_) return exception(resp, slave, fc, kIllegalAddress, diag);
        if (directory_.touches(address, count))             /* read-only registry directory (#71) */
            return directory_.read(core, diag, now_ms, slave, fc, address, count, resp, cap);
        if (mailbox_.touches(address, count))               /* manifest mailbox reply window (#22): default deny */
            return mailbox_.read(core, diag, slave, fc, address, count, resp, cap);
        return mapped_.read(core, diag, now_ms, slave, fc, address, count, resp, cap);
    }
    if (fc == kFcWriteSingle) {
        if (n != 8) { diag.rtu_bad_frames++; return 0; }
        address = be16(f + 2); values[0] = be16(f + 4); count = 1;
    } else if (fc == kFcWriteMultiple) {
        if (n < 9) { diag.rtu_bad_frames++; return 0; }
        address = be16(f + 2); count = be16(f + 4);
        const bool full_v2 = v2 && address == window_first && count == kEnergyV2Words;
        if (count < 1 || (count > kMaxWriteRegs && !full_v2) || f[6] != 2 * count || n != (size_t)9 + f[6])
            return exception(resp, slave, fc, kIllegalValue, diag);
        for (int i = 0; i < count; i++) values[i] = be16(f + 7 + 2 * i);
    } else {
        return exception(resp, slave, fc, kIllegalFunction, diag);
    }
    if (live_ && address >= kClockBase && address < kClockBase + kClockWords) {
        if (fc != kFcWriteMultiple || address != kClockBase || count != kClockWords)
            return exception(resp, slave, fc, kIllegalAddress, diag);
        if (!accept_clock(now_ms, values)) {
            diag.rtu_write_rejected++;
            return exception(resp, slave, fc, kIllegalValue, diag);
        }
        diag.rtu_frames_ok++;
        memcpy(resp, f, 6);
        return seal(resp, 6);
    }
    if(address>=GMR_CABINET_VIEW && address<GMR_CABINET_FEEDBACK+GMR_CABINET_WORDS &&
       gmr_cabinet_bound(core.registry())){
        if(fc!=kFcWriteMultiple || address!=GMR_CABINET_FEEDBACK || count!=GMR_CABINET_WORDS){
            diag.rtu_access_denied++;
            return exception(resp,slave,fc,kIllegalAddress,diag);
        }
        if(!core.source_alive()){
            diag.rtu_source_not_alive++;
            return exception(resp,slave,fc,6,diag);
        }
        if(!gmr_cabinet_feedback(core.registry(),values,now_ms)){
            diag.rtu_write_rejected++;
            return exception(resp,slave,fc,kIllegalValue,diag);
        }
        diag.rtu_frames_ok++;
        diag.rtu_mapped_writes++;
        diag.updates_accepted++;
        memcpy(resp,f,6);
        return seal(resp,6);
    }
#if HMI_WATER_LIVE
    if (live_ && address >= 3000 && address < 4000) {
        const uint8_t err = fc == kFcWriteMultiple ? water_.accept(now_ms, address, values, count)
                                                   : (uint8_t)kIllegalAddress;
        if (err) {
            diag.updates_rejected++;
            return exception(resp, slave, fc, err, diag);
        }
        diag.rtu_frames_ok++;
        diag.updates_accepted++;
        memcpy(resp, f, 6);
        return seal(resp, 6);
    }
#endif
    if (directory_.touches(address, count)) {                /* the directory window is never writable */
        diag.rtu_access_denied++;
        return exception(resp, slave, fc, kIllegalAddress, diag);
    }
    if (mailbox_.touches(address, count)) {                  /* the manifest mailbox takes exactly one request write (#22) */
        const size_t refused = mailbox_.write(core, diag, now_ms, slave, fc, address, values, count, resp, cap);
        if (refused) return refused;
        memcpy(resp, f, 6);
        return seal(resp, 6);
    }
    const bool inside = (int)address >= window_first && (int)address + count - 1 <= window_last;
    const bool touches = (int)address <= window_last && (int)address + count - 1 >= window_first;
    if (!inside && touches) {                               /* straddling the bank is never a mapped write */
        diag.rtu_access_denied++;
        return exception(resp, slave, fc, kIllegalAddress, diag);
    }
    if (!inside) {
        if (live_) return exception(resp, slave, fc, kIllegalAddress, diag);
        diag.rtu_frames_ok++;
        const size_t refused = mapped_.write(core, diag, now_ms, slave, fc, address, values, count, resp, cap);
        if (refused) return refused;
        memcpy(resp, f, 6);                                 /* both write functions echo address + value/quantity */
        return seal(resp, 6);
    }
    diag.rtu_frames_ok++;
    if (v2) {
        const uint8_t error = fc == kFcWriteMultiple && count == kEnergyV2Words
            ? energy_v2(core, diag, now_ms, values) : (uint8_t)kIllegalValue;
        if (error) {
            diag.updates_rejected++;
            return exception(resp, slave, fc, error, diag);
        }
        memcpy(resp, f, 6);
        return seal(resp, 6);
    }
    pending_commit_ = false;
    write_registers(core, diag, now_ms, address, values, count);
    /* Registry acceptance is part of the transaction: a refused batch is answered with a Modbus
     * server failure, the sequence does not advance, and the same commit can be sent again. */
    if (!core.flush(now_ms)) {
        pending_commit_ = false;
        diag.updates_rejected++;
        return exception(resp, slave, fc, kServerFailure, diag);
    }
    if (pending_commit_) {
        pending_commit_ = false;
        committed_before_ = true;
        last_commit_ = pending_sequence_;
        diag.updates_accepted++;
    }
    memcpy(resp, f, 6);                             /* both write functions echo address + value/quantity */
    return seal(resp, 6);
}

}  // namespace detail
}  // namespace smarthome
