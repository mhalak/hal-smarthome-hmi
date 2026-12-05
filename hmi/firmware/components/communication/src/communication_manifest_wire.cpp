#include "communication_manifest_wire.h"

#include <string.h>

namespace smarthome {

namespace {

enum class Step { BEGIN, CHUNK, COMMIT, ABORT };

const char *step_name(Step s) {
    switch (s) {
    case Step::BEGIN: return "begin";
    case Step::CHUNK: return "chunk";
    case Step::COMMIT: return "commit";
    case Step::ABORT: return "abort";
    }
    return "begin";
}

bool step_of(const char *suffix, Step *out) {
    static const Step all[] = {Step::BEGIN, Step::CHUNK, Step::COMMIT, Step::ABORT};
    for (Step s : all) {
        if (strcmp(suffix, step_name(s)) == 0) {
            *out = s;
            return true;
        }
    }
    return false;
}

struct Writer {
    WireReply *r;
    void put(char c) {
        if (r->length + 1 < COMM_MANIFEST_REPLY_MAX) r->text[r->length++] = c;
        r->text[r->length] = '\0';
    }
    void put(const char *s) { while (*s) put(*s++); }
    void put_u32(uint32_t v) {
        char digits[10];
        int n = 0;
        do { digits[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v);
        while (n) put(digits[--n]);
    }
};

void reply(WireReply *out, uint32_t session, const char *step, StageResult r) {
    out->length = 0;
    out->text[0] = '\0';
    Writer w{out};
    w.put("v1;");
    w.put_u32(session);
    w.put(';');
    w.put(step);
    if (r == StageResult::OK) {
        w.put(";ok");
    } else {
        w.put(";err;");
        w.put(stage_result_code(r));
    }
}

bool hex_digit(char c, unsigned *v) {
    if (c >= '0' && c <= '9') { *v = static_cast<unsigned>(c - '0'); return true; }
    if (c >= 'a' && c <= 'f') { *v = static_cast<unsigned>(c - 'a' + 10); return true; }
    return false;
}

// Plain decimal: 1..max_digits digits, no sign, no leading zero (except the single digit "0"), no overflow of 64 bits.
bool parse_dec(const char *s, size_t n, size_t max_digits, uint64_t *out) {
    if (n == 0 || n > max_digits) return false;
    if (n > 1 && s[0] == '0') return false;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        const uint64_t d = static_cast<uint64_t>(s[i] - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

struct Field { const char *p; size_t n; };

}  // namespace

const char *stage_result_code(StageResult r) {
    switch (r) {
    case StageResult::OK: return "ok";
    case StageResult::DISABLED: return "disabled";
    case StageResult::UNAUTHORIZED: return "unauthorized";
    case StageResult::BAD_REQUEST: return "bad_request";
    case StageResult::BUSY: return "busy";
    case StageResult::NO_SESSION: return "no_session";
    case StageResult::WRONG_SESSION: return "wrong_session";
    case StageResult::RANGE: return "range";
    case StageResult::GAP: return "gap";
    case StageResult::OVERLAP: return "overlap";
    case StageResult::CONFLICT: return "conflict";
    case StageResult::INCOMPLETE: return "incomplete";
    case StageResult::CRC: return "crc";
    case StageResult::STALE_REVISION: return "stale";
    case StageResult::TIMEOUT: return "timeout";
    case StageResult::NOT_READY: return "not_ready";
    case StageResult::APPLY_FAILED: return "apply_failed";
    }
    return "bad_request";
}

bool ManifestWire::on_message(uint64_t now_ms, uint32_t principal, const char *suffix, const uint8_t *payload,
                              size_t length, WireReply *out) {
    Step step;
    if (!out || !suffix || !step_of(suffix, &step)) return false;
    const char *name = step_name(step);
    const char *text = reinterpret_cast<const char *>(payload);

    if (!payload || length == 0 || length > COMM_MANIFEST_MAX_FRAME) {
        reply(out, 0, name, StageResult::BAD_REQUEST);
        return true;
    }
    // Lowercase ASCII only: digits, a-f, the version letter and the delimiter. Anything else is ambiguous input.
    Field f[6];
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= length; i++) {
        if (i < length) {
            const char c = text[i];
            const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == 'v' || c == ';';
            if (!ok) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }
        }
        if (i == length || text[i] == ';') {
            if (count == 6 || i == start) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }   // too many or empty field
            f[count++] = Field{text + start, i - start};
            start = i + 1;
        }
    }
    static const size_t expected[] = {5, 4, 2, 2};
    if (count != expected[static_cast<int>(step)] || f[0].n != 2 || f[0].p[0] != 'v' || f[0].p[1] != '1') {
        reply(out, 0, name, StageResult::BAD_REQUEST);
        return true;
    }
    uint64_t session64 = 0;
    if (!parse_dec(f[1].p, f[1].n, 10, &session64) || session64 == 0 || session64 > UINT32_MAX) {   // 0 names no session
        reply(out, 0, name, StageResult::BAD_REQUEST);
        return true;
    }
    const uint32_t session = static_cast<uint32_t>(session64);

    StageResult r = StageResult::BAD_REQUEST;
    switch (step) {
    case Step::BEGIN: {
        uint64_t revision = 0, total = 0;
        uint32_t crc = 0;
        bool ok = parse_dec(f[2].p, f[2].n, 20, &revision) && parse_dec(f[3].p, f[3].n, 7, &total) && f[4].n == 8;
        for (size_t i = 0; ok && i < 8; i++) {
            unsigned v = 0;
            if (!hex_digit(f[4].p[i], &v)) { ok = false; break; }   // never use a nibble that did not parse
            crc = (crc << 4) | v;
        }
        if (!ok) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }
        r = stage_.begin(now_ms, principal, session, revision, static_cast<size_t>(total), crc);
        break;
    }
    case Step::CHUNK: {
        uint64_t offset = 0;
        const size_t hex_len = f[3].n;
        if (!parse_dec(f[2].p, f[2].n, 5, &offset) || (hex_len & 1u)) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }
        if (hex_len / 2 > COMM_MANIFEST_MAX_CHUNK) {
            for (size_t i = 0; i < hex_len; i++) {                   // lexically valid but too long: range, not a frame error
                unsigned v = 0;
                if (!hex_digit(f[3].p[i], &v)) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }
            }
            reply(out, session, name, StageResult::RANGE);
            return true;
        }
        uint8_t data[COMM_MANIFEST_MAX_CHUNK];
        for (size_t i = 0; i < hex_len / 2; i++) {
            unsigned hi = 0, lo = 0;
            if (!hex_digit(f[3].p[2 * i], &hi) || !hex_digit(f[3].p[2 * i + 1], &lo)) { reply(out, 0, name, StageResult::BAD_REQUEST); return true; }
            data[i] = static_cast<uint8_t>(hi << 4 | lo);
        }
        r = stage_.chunk(now_ms, principal, session, static_cast<size_t>(offset), data, hex_len / 2);
        break;
    }
    case Step::COMMIT:
        r = stage_.commit(now_ms, principal, session);
        break;
    case Step::ABORT:
        r = stage_.abort(principal, session);
        break;
    }
    reply(out, session, name, r);
    return true;
}

StageResult ManifestWire::finish_apply(const StageJob &job, int status, WireReply *out) {
    const StageResult r = stage_.finish_apply(job, status);
    if (r == StageResult::OK) {
        uint64_t revision = 0;
        stage_.take_ack(job.principal, job.session, &revision);   // the confirmation is reported exactly once, now
    }
    if (out) reply(out, job.session, "applied", r);
    return r;
}

}  // namespace smarthome
