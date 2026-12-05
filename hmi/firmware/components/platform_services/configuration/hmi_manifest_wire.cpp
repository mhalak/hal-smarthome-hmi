#include "hmi_manifest_wire.h"
#include <charconv>
#include <cerrno>
#include <limits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>

namespace {
using View = std::string_view;

View take(View &input, char separator)
{
    const auto end = input.find(separator);
    const auto token = input.substr(0, end);
    input = end == View::npos ? View{} : input.substr(end + 1);
    return token;
}

template<size_t N> bool copy(View text, char (&out)[N])
{
    if (text.size() >= N) return false;
    if (!text.empty()) std::memcpy(out, text.data(), text.size());
    out[text.size()] = 0;
    return true;
}

template<class T> bool integer(View text, T &out)
{
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), out);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool number(View text, double &out)
{
    char buffer[64];
    if (text.empty() || !copy(text, buffer)) return false;
    for (char c : text)
        if (!(c >= '0' && c <= '9') && c != '-' && c != '+' &&
            c != '.' && c != 'e' && c != 'E') return false;
    char *end = nullptr;
    errno = 0;
    out = std::strtod(buffer, &end);
    return errno != ERANGE && end == buffer + text.size() && std::isfinite(out);
}

bool metadata_value(View text, gmr_collection_meta_t &meta)
{
    switch (meta.type) {
    case GMR_TEXT: return copy(text, meta.value.text);
    case GMR_BOOL:
        if (text != "0" && text != "1") return false;
        meta.value.boolean = text == "1";
        return true;
    case GMR_I32: return integer(text, meta.value.i32);
    case GMR_U32: return integer(text, meta.value.u32);
    case GMR_F32: {
        double value;
        if (!number(text, value) || std::fabs(value) > std::numeric_limits<float>::max()) return false;
        meta.value.f32 = static_cast<float>(value);
        return std::isfinite(meta.value.f32);
    }
    case GMR_F64: return number(text, meta.value.f64);
    default: return false;
    }
}

bool parse_meta(View token, const gmr_collection_schema_t &schema, gmr_collection_meta_t &meta)
{
    const auto equals = token.find('=');
    if (equals == View::npos || equals + 1 == token.size() ||
        token.find('=', equals + 1) != View::npos) return false;
    const auto key = token.substr(0, equals);
    for (size_t i = 0; i < schema.metadata_count; ++i) {
        const auto &def = schema.metadata[i];
        if (key != def.id) continue;
        if (!copy(key, meta.id)) return false;
        meta.type = def.type;
        return metadata_value(token.substr(equals + 1), meta);
    }
    return false;
}
}

extern "C" hmi_gmr_config_status_t hmi_manifest_wire_apply(hmi_gmr_config_t *config,
    const gmr_collection_schema_t *schemas, size_t schema_count,
    uint64_t revision, const uint8_t *body, size_t size)
{
    constexpr auto rejected = HMI_GMR_CONFIG_REJECTED;
    if (!config || !schemas || !schema_count || schema_count > GMR_COLLECTION_MAX_SCHEMAS ||
        !revision || !body || !size || size > HMI_MANIFEST_WIRE_MAX || body[size - 1] != '\n')
        return rejected;

    // Count actual records/tokens first so temporary storage scales with the
    // bounded payload rather than the maximum possible registry capacity.
    size_t instance_count = 0, metadata_count = 0;
    View input(reinterpret_cast<const char *>(body), size);
    for (char c : input)
        if (static_cast<unsigned char>(c) < 0x20 && c != '\n') return rejected;
    for (View remaining = input; !remaining.empty();) {
        const auto line = take(remaining, '\n');
        if (line.size() < 2 || line[1] != ';' || line.back() == ';') return rejected;
        if (line[0] == 'I') {
            ++instance_count;
            size_t separators = 0;
            for (char c : line) if (c == ';') ++separators;
            if (separators < 2 || separators - 2 > GMR_COLLECTION_MAX_METADATA) return rejected;
            metadata_count += separators - 2;
        } else if (line[0] != 'S') return rejected;
    }
    if (instance_count > GMR_MAX_CAPACITY) return rejected;
    std::unique_ptr<gmr_collection_instance_t[]> instances(
        new(std::nothrow) gmr_collection_instance_t[instance_count]{});
    std::unique_ptr<gmr_collection_meta_t[]> metadata(
        new(std::nothrow) gmr_collection_meta_t[metadata_count]{});
    if (!instances || !metadata) return HMI_GMR_CONFIG_CAPACITY;
    gmr_collection_manifest_entry_t entries[GMR_COLLECTION_MAX_SCHEMAS]{};
    size_t used_entries = 0, used_instances = 0, used_metadata = 0;
    const gmr_collection_schema_t *schema = nullptr;

    while (!input.empty()) {
        auto line = take(input, '\n');
        const char kind = line[0];
        line.remove_prefix(2);
        const auto id = take(line, ';');
        if (kind == 'S') {
            if (used_entries == schema_count) return rejected;
            schema = nullptr;
            for (size_t i = 0; i < schema_count; ++i)
                if (id == schemas[i].id) { schema = &schemas[i]; break; }
            auto &entry = entries[used_entries++];
            if (!schema || line.empty() || line.front() == '0' ||
                !copy(id, entry.schema_id) || !integer(line, entry.schema_version) ||
                entry.schema_version != schema->version) return rejected;
            entry.instances = instances.get() + used_instances;
            continue;
        }
        if (!schema || used_instances >= instance_count) return rejected;
        auto &entry = entries[used_entries - 1];
        auto &instance = instances[used_instances++];
        const auto label = take(line, ';');
        if (!copy(id, instance.id) || label.empty() || !copy(label, instance.label)) return rejected;
        instance.metadata = metadata.get() + used_metadata;
        while (!line.empty()) {
            const auto token = take(line, ';');
            if (used_metadata >= metadata_count ||
                !parse_meta(token, *schema, metadata[used_metadata])) return rejected;
            ++used_metadata;
            ++instance.metadata_count;
        }
        ++entry.instance_count;
    }
    const gmr_collection_manifest_t manifest{revision, entries, used_entries};
    return hmi_gmr_config_apply(config, &manifest);
}
