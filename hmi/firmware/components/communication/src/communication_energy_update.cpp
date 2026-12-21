// Consumer of smarthome.energy.update/1 (#104): one strict JSON message with every
// live energy value. A small recursive-descent parser instead of a general JSON
// library, because the contract needs what libraries discard: the source text of
// each number (decimals are counted, never rounded), duplicate keys at every level,
// a nesting limit and exact UTF-8 rules. Behaviour is fixed by the shared fixtures
// and the Python reference consumer tools/energy_update.py.
#include "communication_energy_update.h"

#include "communication_water.h"
#include "communication_presence.h"
#include <cstdlib>
#include <cmath>
#include <cstring>

namespace {

struct Limits { int64_t low, high; uint8_t decimals; };

const char *const kKeys[ENERGY_UPDATE_FIELD_COUNT] = {
    "pv_w", "grid_w", "house_w", "l1_a", "l2_a", "l3_a", "l1_w", "l2_w", "l3_w",
    "pv_today_kwh", "house_today_kwh", "vt_kwh", "nt_kwh", "battery_w", "battery_pct"};
const Limits kLimits[ENERGY_UPDATE_FIELD_COUNT] = {
    {0, 1000000, 0}, {-1000000, 1000000, 0}, {0, 1000000, 0},
    {0, 1000, 1}, {0, 1000, 1}, {0, 1000, 1},
    {-1000000, 1000000, 0}, {-1000000, 1000000, 0}, {-1000000, 1000000, 0},
    {0, 1000000, 3}, {0, 1000000, 3}, {0, 1000000, 3}, {0, 1000000, 3},
    {-1000000, 1000000, 0}, {0, 100, 1}};
const Limits kConsumerPower = {0, 1000000, 0};
const int64_t kPow10[] = {1, 10, 100, 1000};

enum Kind { kAbsent, kNull, kBool, kNumber, kString, kContainer, kList };

// One captured value: only numbers keep their source text.
struct Scalar {
    Kind kind = kAbsent;
    const uint8_t *text = nullptr;
    size_t length = 0;
};

struct Entry {
    bool shaped = false;              // an object with exactly "name" and "w"
    bool name_ok = false;             // 1..20 printable ASCII characters
    char name[ENERGY_UPDATE_NAME_MAX + 1] = {};
    Scalar power;
};

bool utf8_valid(const uint8_t *p, size_t n)
{
    size_t i = 0;
    while (i < n) {
        const uint8_t c = p[i];
        if (c < 0x80) { i++; continue; }
        size_t extra;
        uint8_t lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) extra = 1;
        else if (c == 0xE0) { extra = 2; lo = 0xA0; }
        else if ((c >= 0xE1 && c <= 0xEC) || c == 0xEE || c == 0xEF) extra = 2;
        else if (c == 0xED) { extra = 2; hi = 0x9F; }
        else if (c == 0xF0) { extra = 3; lo = 0x90; }
        else if (c >= 0xF1 && c <= 0xF3) extra = 3;
        else if (c == 0xF4) { extra = 3; hi = 0x8F; }
        else return false;
        if (n - i <= extra) return false;
        if (p[i + 1] < lo || p[i + 1] > hi) return false;
        for (size_t k = 2; k <= extra; k++)
            if (p[i + k] < 0x80 || p[i + k] > 0xBF) return false;
        i += extra + 1;
    }
    return true;
}

int hex(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

class Parser {
public:
    Parser(const uint8_t *p, size_t n, energy_update_scratch_t *s) : p_(p), end_(p + n), s_(s) {}

    // Parses the whole message; false means it is rejected.
    bool message(Scalar *version, Scalar fields[ENERGY_UPDATE_FIELD_COUNT], Kind *consumers,
                 Entry entries[ENERGY_UPDATE_MAX_CONSUMERS], size_t *entry_count)
    {
        consumers_ = consumers;
        entries_ = entries;
        entry_count_ = entry_count;
        ws();
        if (!peek('{')) return false;
        const bool ok = object(1, [&](const char *key, size_t len) -> bool {
            if (len == 1 && key[0] == 'v') return capture(2, version);
            for (int i = 0; i < ENERGY_UPDATE_FIELD_COUNT; i++)
                if (equal(key, len, kKeys[i])) return capture(2, &fields[i]);
            if (equal(key, len, "consumers")) return consumer_list(2);
            return false;                                       // unknown key: out of contract
        });
        if (!ok) return false;
        ws();
        return p_ == end_;
    }

#if HMI_PRESENCE_LIVE
    bool presence(PresenceValue &occupied)
    {
        bool version = false, value = false;
        const bool ok = object(1, [&](const char *key, size_t len) {
            ws();
            if (equal(key, len, "v")) {
                version = literal("1");
                return version;
            }
            if (!equal(key, len, "occupied")) return false;
            if (literal("true")) occupied = PresenceValue::Occupied;
            else if (literal("false")) occupied = PresenceValue::Vacant;
            else if (literal("null")) occupied = PresenceValue::Unknown;
            else return false;
            value = true;
            return true;
        });
        ws();
        return ok && version && value && p_ == end_;
    }
#endif

#if HMI_WATER_LIVE
    // Optional scalars cannot override the main meter or leak sensor.
    bool softener_field(const char *key,size_t len,gmr_softener_t &s)
    {
        if(peek('{') || peek('['))return false;
        if(equal(key,len,"state")){
            if(literal("\"online\""))s.status=GMR_SOFT_ONLINE;
            else if(literal("\"offline\""))s.status=GMR_SOFT_OFFLINE;
            else if(literal("\"regenerating\""))s.status=GMR_SOFT_REGENERATING;
            else if(literal("\"holiday\""))s.status=GMR_SOFT_HOLIDAY;
            else if(literal("\"fault\""))s.status=GMR_SOFT_FAULT;
            else return capture(2,nullptr);
            return true;
        }
        if(equal(key,len,"regen_enabled") || equal(key,len,"holiday")){
            auto &flag=equal(key,len,"holiday")?s.holiday:s.enabled;
            if(literal("true"))flag=GMR_SOFT_ON;
            else if(literal("false"))flag=GMR_SOFT_OFF;
            else return capture(2,nullptr);
            return true;
        }
        struct Field {const char *name; unsigned bit; double gmr_softener_t::*target; double max;};
        static const Field fields[]={
            {"salt_pct",GMR_SOFT_SALT,&gmr_softener_t::salt_pct,100},
            {"available_l",GMR_SOFT_AVAILABLE,&gmr_softener_t::available_l,10000000},
            {"flow_lpm",GMR_SOFT_FLOW,&gmr_softener_t::flow_lpm,100000},
            {"regen_days",GMR_SOFT_DAYS,&gmr_softener_t::regen_days,10000},
            {"regen_pct",GMR_SOFT_PROGRESS,&gmr_softener_t::regen_pct,100},
            {"salt_added_kg",GMR_SOFT_ADDED,&gmr_softener_t::added_kg,1000000},
            {"refill_days",GMR_SOFT_REFILL,&gmr_softener_t::refill_days,1000000}
        };
        for(const auto &f:fields){
            if(!equal(key,len,f.name))continue;
            Scalar n;
            if(!capture(2,&n))return false;
            char text[48];
            if(n.kind!=kNumber || n.length>=sizeof text)return true;
            std::memcpy(text,n.text,n.length);
            text[n.length]=0;
            char *end=nullptr;
            const double value=std::strtod(text,&end);
            if(end!=text+n.length || !std::isfinite(value) || value<0 || value>f.max)return true;
            if(f.bit==GMR_SOFT_REFILL && std::floor(value)!=value)return true;
            s.*(f.target)=value;
            s.valid|=f.bit;
            return true;
        }
        return capture(2,nullptr);
    }

    // Same bounded JSON lexer and duplicate-key guard, separate Water v1 schema.
    bool water(gmr_water_t &out)
    {
        unsigned seen=0;
        const bool ok=object(1,[&](const char *key,size_t len) {
            ws();
            if(equal(key,len,"v")){
                seen|=32;
                return literal("1");
            }
            if(equal(key,len,"mechroom_leak")){
                seen|=64;
                if(literal("true"))out.leak=GMR_WATER_WET;
                else if(literal("false"))out.leak=GMR_WATER_DRY;
                else if(!literal("null"))return false;
                return true;
            }
            if(equal(key,len,"main_valve_protection")){
                if(literal("\"armed\""))out.protection=GMR_PROTECTION_ARMED;
                else if(literal("\"disarmed\""))out.protection=GMR_PROTECTION_DISARMED;
                else return !peek('{') && !peek('[') && capture(2,nullptr);
                return true;
            }
            gmr_guard_flag_t *flag=nullptr;
            if(equal(key,len,"main_valve_gateway_ready"))flag=&out.gateway.ready;
            else if(equal(key,len,"main_valve_gateway_locked"))flag=&out.gateway.locked;
            else if(equal(key,len,"main_valve_gateway_lock_pending"))flag=&out.gateway.lock_pending;
            else if(equal(key,len,"main_valve_open_pending"))flag=&out.gateway.open_pending;
            else if(equal(key,len,"main_valve_open_permitted"))flag=&out.gateway.open_permitted;
            else if(equal(key,len,"main_valve_hmi_open_permitted"))flag=&out.gateway.hmi_open_permitted;
            if(flag){
                if(literal("true"))*flag=GMR_GUARD_YES;
                else if(literal("false"))*flag=GMR_GUARD_NO;
                else return !peek('{') && !peek('[') && capture(2,nullptr);
                return true;
            }
            if(equal(key,len,"main_valve_leak")){
                if(literal("true"))out.group_leak=GMR_WATER_WET;
                else if(literal("false"))out.group_leak=GMR_WATER_DRY;
                else return !peek('{') && !peek('[') && capture(2,nullptr);
                return true;
            }
            if(equal(key,len,"main_valve_position")){
                if(literal("\"open\""))out.position=GMR_VALVE_OPEN;
                else if(literal("\"closed\""))out.position=GMR_VALVE_CLOSED;
                else return !peek('{') && !peek('[') && capture(2,nullptr);
                return true;
            }
            if(equal(key,len,"main_valve_relay")){
                if(literal("\"on\""))out.relay=GMR_RELAY_ON;
                else if(literal("\"off\""))out.relay=GMR_RELAY_OFF;
                else return !peek('{') && !peek('[') && capture(2,nullptr);
                return true;
            }
            if(len>9 && !std::memcmp(key,"softener_",9))
                return softener_field(key+9,len-9,out.softener);
            // Optional scalar extensions. A bad criterion must not hide a leak alarm.
            if(len>8 && !std::memcmp(key,"filter",6) && key[6]>='1' && key[6]<='3'){
                auto &filter=out.filters[key[6]-'1'];
                const bool model=equal(key+7,len-7,"_model");
                if(model || equal(key+7,len-7,"_due_date")){
                    if(!peek('"'))return !peek('{') && !peek('[') && capture(2,nullptr);
                    const size_t start=used_;
                    if(!string(true))return false;
                    const size_t size=used_-start;
                    used_=start;
                    const char *text=s_->arena+start;
                    if(model){
                        if(!size || size>=sizeof filter.model)return true;
                        for(size_t i=0;i<size;i++){
                            const char c=text[i];
                            if(!(c>='A'&&c<='Z') && !(c>='0'&&c<='9') && c!='-')return true;
                        }
                        std::memcpy(filter.model,text,size);
                    }else if(valid_date(text,size))std::memcpy(filter.due_date,text,size);
                    return true;
                }
                const unsigned bit=equal(key+7,len-7,"_volume_pct")?GMR_FILTER_VOLUME:
                    equal(key+7,len-7,"_age_pct")?GMR_FILTER_AGE:
                    equal(key+7,len-7,"_volume_l")?GMR_FILTER_LITRES:
                    equal(key+7,len-7,"_age_days")?GMR_FILTER_DAYS:
                    equal(key+7,len-7,"_capacity_l")?GMR_FILTER_CAPACITY:
                    equal(key+7,len-7,"_lifetime_days")?GMR_FILTER_LIFETIME:
                    equal(key+7,len-7,"_price_cents")?GMR_FILTER_PRICE:0;
                if(bit){
                    if(bit==GMR_FILTER_VOLUME || bit==GMR_FILTER_AGE)filter.enabled|=bit;
                    Scalar s;
                    if(peek('{') || peek('[') || !capture(2,&s))return false;
                    char buf[48];
                    if(s.kind!=kNumber || s.length>=sizeof buf)return true;
                    std::memcpy(buf,s.text,s.length);
                    buf[s.length]=0;
                    char *end=nullptr;
                    const double value=std::strtod(buf,&end);
                    if(end!=buf+s.length || !std::isfinite(value) || value<0)return true;
                    switch(bit){
                    case GMR_FILTER_VOLUME: filter.volume_pct=value; break;
                    case GMR_FILTER_AGE: filter.age_pct=value; break;
                    case GMR_FILTER_LITRES: filter.volume_l=value; break;
                    case GMR_FILTER_DAYS:
                        if(value>UINT32_MAX || std::floor(value)!=value)return true;
                        filter.age_days=static_cast<uint32_t>(value);
                        break;
                    case GMR_FILTER_CAPACITY:
                        if(value<1 || value>100000000 || std::floor(value)!=value)return true;
                        filter.capacity_l=static_cast<uint32_t>(value);
                        break;
                    case GMR_FILTER_LIFETIME:
                        if(value<1 || value>36500 || std::floor(value)!=value)return true;
                        filter.lifetime_days=static_cast<uint32_t>(value);
                        break;
                    case GMR_FILTER_PRICE:
                        if(value>10000000 || std::floor(value)!=value)return true;
                        filter.price_cents=static_cast<uint32_t>(value);
                        break;
                    }
                    filter.valid|=bit;
                    return true;
                }
            }
            struct Field {const char *key; unsigned bit; double *value;};
            const Field fields[]={
                {"flow_lpm",GMR_WATER_FLOW,&out.flow_lpm},{"total_m3",GMR_WATER_TOTAL,&out.total_m3},
                {"today_m3",GMR_WATER_DAY,&out.today_m3},{"month_m3",GMR_WATER_MONTH,&out.month_m3},
                {"year_m3",GMR_WATER_YEAR,&out.year_m3}};
            for(const auto &f:fields){
                if(!equal(key,len,f.key))continue;
                seen|=f.bit;
                if(literal("null"))return true;
                Scalar n;
                char buf[48];
                if(!number(&n)||n.length>=sizeof buf)return false;
                std::memcpy(buf,n.text,n.length);
                buf[n.length]=0;
                char *end=nullptr;
                *f.value=std::strtod(buf,&end);
                if(end!=buf+n.length||!std::isfinite(*f.value)||*f.value<0)return false;
                out.valid|=f.bit;
                return true;
            }
            // Additive scalar metadata is not a measurement. In particular,
            // relay command state never becomes valve position or leak feedback.
            if(peek('{')||peek('['))return false;
            return capture(2,nullptr);
        });
        ws();
        return ok && seen==127 && p_==end_;
    }
#endif
private:
    static bool valid_date(const char *s,size_t n)
    {
        if(n!=10 || s[4]!='-' || s[7]!='-')return false;
        for(size_t i=0;i<n;i++)
            if(i!=4 && i!=7 && (s[i]<'0' || s[i]>'9'))return false;
        auto pair=[s](size_t i){return (s[i]-'0')*10+s[i+1]-'0';};
        const int year=pair(0)*100+pair(2),month=pair(5),day=pair(8);
        const bool leap=year%4==0 && (year%100!=0 || year%400==0);
        const int days[]={0,31,leap?29:28,31,30,31,30,31,31,30,31,30,31};
        return year>0 && month>0 && month<=12 && day>0 && day<=days[month];
    }
    static bool equal(const char *key, size_t len, const char *name)
    {
        return std::strlen(name) == len && !std::memcmp(key, name, len);
    }
    bool peek(char c) const { return p_ < end_ && *p_ == (uint8_t)c; }
    void ws()
    {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) p_++;
    }
    bool expect(char c)
    {
        ws();
        if (!peek(c)) return false;
        p_++;
        return true;
    }
    bool literal(const char *word)
    {
        const size_t n = std::strlen(word);
        if ((size_t)(end_ - p_) < n || std::memcmp(p_, word, n)) return false;
        p_ += n;
        return true;
    }

    bool put(uint32_t cp)
    {
        uint8_t b[4];
        size_t n;
        if (cp < 0x80) { b[0] = (uint8_t)cp; n = 1; }
        else if (cp < 0x800) { b[0] = (uint8_t)(0xC0 | cp >> 6); b[1] = (uint8_t)(0x80 | (cp & 0x3F)); n = 2; }
        else if (cp < 0x10000) {
            b[0] = (uint8_t)(0xE0 | cp >> 12); b[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
            b[2] = (uint8_t)(0x80 | (cp & 0x3F)); n = 3;
        } else {
            b[0] = (uint8_t)(0xF0 | cp >> 18); b[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
            b[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (uint8_t)(0x80 | (cp & 0x3F)); n = 4;
        }
        if (used_ + n > sizeof s_->arena) return false;
        std::memcpy(s_->arena + used_, b, n);
        used_ += n;
        return true;
    }
    bool hex4(uint32_t *out)
    {
        if (end_ - p_ < 4) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) {
            const int h = hex(p_[i]);
            if (h < 0) return false;
            v = v << 4 | (uint32_t)h;
        }
        p_ += 4;
        *out = v;
        return true;
    }
    // A string at the cursor. With keep, its decoded UTF-8 is appended to the arena
    // (surrogate pairs combined; a lone surrogate is kept as its own code point).
    bool string(bool keep)
    {
        if (!peek('"')) return false;
        p_++;
        while (p_ < end_) {
            const uint8_t c = *p_++;
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') {
                if (keep && !put_byte(c)) return false;
                continue;
            }
            if (p_ >= end_) return false;
            const uint8_t e = *p_++;
            uint32_t cp;
            switch (e) {
            case '"': cp = '"'; break;
            case '\\': cp = '\\'; break;
            case '/': cp = '/'; break;
            case 'b': cp = '\b'; break;
            case 'f': cp = '\f'; break;
            case 'n': cp = '\n'; break;
            case 'r': cp = '\r'; break;
            case 't': cp = '\t'; break;
            case 'u': {
                if (!hex4(&cp)) return false;
                uint32_t low;
                if (cp >= 0xD800 && cp <= 0xDBFF && end_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                    const uint8_t *mark = p_;
                    p_ += 2;
                    if (hex4(&low) && low >= 0xDC00 && low <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    else p_ = mark;                              // not a pair: the next escape stands alone
                }
                break;
            }
            default: return false;
            }
            if (keep && !put(cp)) return false;
        }
        return false;
    }
    bool put_byte(uint8_t c)
    {
        if (used_ >= sizeof s_->arena) return false;
        s_->arena[used_++] = (char)c;
        return true;
    }
    bool number(Scalar *out)
    {
        const uint8_t *start = p_;
        if (peek('-')) p_++;
        if (peek('0')) p_++;
        else if (p_ < end_ && *p_ >= '1' && *p_ <= '9') { while (p_ < end_ && *p_ >= '0' && *p_ <= '9') p_++; }
        else return false;
        if (peek('.')) {
            p_++;
            if (!(p_ < end_ && *p_ >= '0' && *p_ <= '9')) return false;
            while (p_ < end_ && *p_ >= '0' && *p_ <= '9') p_++;
        }
        if (peek('e') || peek('E')) {
            p_++;
            if (peek('+') || peek('-')) p_++;
            if (!(p_ < end_ && *p_ >= '0' && *p_ <= '9')) return false;
            while (p_ < end_ && *p_ >= '0' && *p_ <= '9') p_++;
        }
        if (out) { out->kind = kNumber; out->text = start; out->length = (size_t)(p_ - start); }
        return true;
    }
    // Any value; `level` is the nesting level it has if it is an array or object.
    bool capture(int level, Scalar *out)
    {
        ws();
        if (p_ >= end_) return false;
        Scalar ignored;
        Scalar *s = out ? out : &ignored;
        *s = Scalar();
        switch (*p_) {
        case '"': s->kind = kString; return string(false);
        case '{': s->kind = kContainer; return object(level, [&](const char *, size_t) { return capture(level + 1, nullptr); });
        case '[': s->kind = kContainer; return array(level, [&](size_t) { return capture(level + 1, nullptr); });
        case 't': s->kind = kBool; return literal("true");
        case 'f': s->kind = kBool; return literal("false");
        case 'n': s->kind = kNull; return literal("null");
        default: return number(s);
        }
    }
    template <class Member>
    bool object(int level, Member &&member)
    {
        if (level > ENERGY_UPDATE_MAX_DEPTH || !expect('{')) return false;
        const size_t keys_mark = keys_, arena_mark = used_;
        bool ok = true;
        ws();
        if (peek('}')) p_++;
        else {
            for (;;) {
                ws();
                const size_t start = used_;
                if (keys_ >= ENERGY_UPDATE_MAX_KEYS || !string(true)) { ok = false; break; }
                const size_t len = used_ - start;
                for (size_t k = keys_mark; k < keys_; k++)
                    if (s_->key_length[k] == len && !std::memcmp(s_->arena + s_->key_offset[k], s_->arena + start, len)) {
                        ok = false;                             // duplicate key
                        break;
                    }
                if (!ok) break;
                s_->key_offset[keys_] = (uint16_t)start;
                s_->key_length[keys_] = (uint16_t)len;
                keys_++;
                if (!expect(':') || !member(s_->arena + start, len)) { ok = false; break; }
                ws();
                if (peek(',')) { p_++; continue; }
                if (peek('}')) { p_++; break; }
                ok = false;
                break;
            }
        }
        keys_ = keys_mark;
        used_ = arena_mark;
        return ok;
    }
    template <class Element>
    bool array(int level, Element &&element)
    {
        if (level > ENERGY_UPDATE_MAX_DEPTH || !expect('[')) return false;
        ws();
        if (peek(']')) { p_++; return true; }
        for (size_t i = 0;; i++) {
            if (!element(i)) return false;
            ws();
            if (peek(',')) { p_++; continue; }
            if (peek(']')) { p_++; return true; }
            return false;
        }
    }
    // The consumers value: null is missing, a list is checked entry by entry,
    // anything else makes the list invalid (but must still be well formed).
    bool consumer_list(int level)
    {
        ws();
        if (!peek('[')) {
            Scalar s;
            if (!capture(level, &s)) return false;
            *consumers_ = s.kind == kNull ? kNull : kContainer;
            return true;
        }
        *consumers_ = kList;
        return array(level, [&](size_t i) { return consumer(level + 1, i); });
    }
    bool consumer(int level, size_t index)
    {
        Entry scratch_entry;
        Entry *e = index < ENERGY_UPDATE_MAX_CONSUMERS ? &entries_[index] : &scratch_entry;
        *e = Entry();
        *entry_count_ = index + 1;
        ws();
        if (!peek('{')) return capture(level, nullptr);
        bool has_name = false, has_power = false, other = false;
        const bool ok = object(level, [&](const char *key, size_t len) -> bool {
            if (equal(key, len, "name")) {
                has_name = true;
                ws();
                if (!peek('"')) return capture(level + 1, nullptr);
                const size_t start = used_;
                if (!string(true)) return false;
                const size_t n = used_ - start;
                bool printable = n >= 1 && n <= ENERGY_UPDATE_NAME_MAX;
                for (size_t k = 0; printable && k < n; k++)
                    printable = s_->arena[start + k] >= 0x20 && s_->arena[start + k] <= 0x7E;
                if (printable) { std::memcpy(e->name, s_->arena + start, n); e->name[n] = 0; }
                e->name_ok = printable;
                used_ = start;
                return true;
            }
            if (equal(key, len, "w")) { has_power = true; return capture(level + 1, &e->power); }
            other = true;
            return capture(level + 1, nullptr);
        });
        e->shaped = has_name && has_power && !other;
        return ok;
    }

    const uint8_t *p_, *end_;
    energy_update_scratch_t *s_;
    size_t used_ = 0, keys_ = 0;
    Kind *consumers_ = nullptr;
    Entry *entries_ = nullptr;
    size_t *entry_count_ = nullptr;
};

energy_update_value_t evaluate(const Scalar &s, const Limits &l)
{
    const energy_update_value_t invalid = {ENERGY_UPDATE_INVALID, NAN};
    if (s.kind == kAbsent || s.kind == kNull) return {ENERGY_UPDATE_MISSING, NAN};
    if (s.kind != kNumber) return invalid;
    const uint8_t *c = s.text, *end = s.text + s.length;
    const bool negative = *c == '-';
    if (negative) c++;
    int64_t whole = 0;
    int digits = 0;
    for (; c < end && *c >= '0' && *c <= '9'; c++) {
        if (++digits > 12) return invalid;                      // far beyond every range
        whole = whole * 10 + (*c - '0');
    }
    int64_t fraction = 0;
    int decimals = 0;
    if (c < end && *c == '.')
        for (c++; c < end && *c >= '0' && *c <= '9'; c++) {
            if (++decimals > l.decimals) return invalid;        // never rounded
            fraction = fraction * 10 + (*c - '0');
        }
    if (c != end) return invalid;                               // exponent notation
    int64_t scaled = whole * kPow10[l.decimals] + fraction * kPow10[l.decimals - decimals];
    if (negative) scaled = -scaled;
    if (scaled < l.low * kPow10[l.decimals] || scaled > l.high * kPow10[l.decimals]) return invalid;
    return {ENERGY_UPDATE_VALID, l.decimals ? (double)scaled / (double)kPow10[l.decimals] : (double)scaled};
}

void fill(energy_update_t *out, energy_update_state_t state)
{
    std::memset(out, 0, sizeof *out);
    for (int i = 0; i < ENERGY_UPDATE_FIELD_COUNT; i++) out->fields[i] = {state, NAN};
    out->consumers_state = state;
}

}  // namespace

#if HMI_PRESENCE_LIVE
bool presence_parse(const uint8_t *p, size_t n, energy_update_scratch_t *scratch, PresenceValue *out)
{
    if (!p || !scratch || !out || !n || n > 64 || !utf8_valid(p,n)) return false;
    PresenceValue decoded = PresenceValue::Unknown;
    if (!Parser(p,n,scratch).presence(decoded)) return false;
    *out = decoded;
    return true;
}
#endif

#if HMI_WATER_LIVE
bool water_parse(const uint8_t *p,size_t n,energy_update_scratch_t *scratch,gmr_water_t *out)
{
    if(!out)return false;
    *out={};
    if(!p||!scratch||!n||n>ENERGY_UPDATE_MAX_PAYLOAD||!utf8_valid(p,n))return false;
    gmr_water_t decoded{};
    if(!Parser(p,n,scratch).water(decoded))return false;
    *out=decoded;
    return true;
}
#endif

extern "C" {

const char *energy_update_field_key(energy_update_field_t field)
{
    return (unsigned)field < ENERGY_UPDATE_FIELD_COUNT ? kKeys[field] : nullptr;
}

void energy_update_clear(energy_update_t *out)
{
    if (out) fill(out, ENERGY_UPDATE_MISSING);
}

void energy_update_expire(energy_update_t *u)
{
    if (!u) return;
    for (int i = 0; i < ENERGY_UPDATE_FIELD_COUNT; i++)
        if (u->fields[i].state != ENERGY_UPDATE_MISSING) u->fields[i] = {ENERGY_UPDATE_STALE, NAN};
    if (u->consumers_state != ENERGY_UPDATE_MISSING) {
        u->consumers_state = ENERGY_UPDATE_STALE;
        u->consumer_count = 0;
    }
}

bool energy_update_parse(const uint8_t *payload, size_t size, energy_update_scratch_t *scratch, energy_update_t *out)
{
    if (!out) return false;
    fill(out, ENERGY_UPDATE_INVALID);
    if (!payload || !scratch || size == 0 || size > ENERGY_UPDATE_MAX_PAYLOAD || !utf8_valid(payload, size)) return false;
    if (size >= 3 && payload[0] == 0xEF && payload[1] == 0xBB && payload[2] == 0xBF) return false;   // byte order mark
    Scalar version, fields[ENERGY_UPDATE_FIELD_COUNT];
    Kind consumers = kAbsent;
    Entry entries[ENERGY_UPDATE_MAX_CONSUMERS];
    size_t entry_count = 0;
    Parser parser(payload, size, scratch);
    if (!parser.message(&version, fields, &consumers, entries, &entry_count)) return false;
    if (version.kind != kNumber || version.length != 1 || version.text[0] != '0' + ENERGY_UPDATE_VERSION) return false;

    out->accepted = true;
    for (int i = 0; i < ENERGY_UPDATE_FIELD_COUNT; i++) out->fields[i] = evaluate(fields[i], kLimits[i]);
    if (consumers == kAbsent || consumers == kNull) {
        out->consumers_state = ENERGY_UPDATE_MISSING;
        return true;
    }
    out->consumers_state = ENERGY_UPDATE_INVALID;
    if (consumers != kList || entry_count > ENERGY_UPDATE_MAX_CONSUMERS) return true;
    for (size_t i = 0; i < entry_count; i++) {
        if (!entries[i].shaped || !entries[i].name_ok) return true;
        for (size_t k = 0; k < i; k++)
            if (!std::strcmp(entries[i].name, entries[k].name)) return true;
    }
    for (size_t i = 0; i < entry_count; i++) {
        std::memcpy(out->consumers[i].name, entries[i].name, sizeof entries[i].name);
        out->consumers[i].power = evaluate(entries[i].power, kConsumerPower);
    }
    out->consumer_count = (uint8_t)entry_count;
    out->consumers_state = ENERGY_UPDATE_VALID;
    return true;
}

}  // extern "C"
