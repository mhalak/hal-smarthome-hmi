// Conformance runner for smarthome.energy.update/1 (#104).
// Usage: energy_update_runner <payload-file|--none> <age_ms> <timeout_ms>
// Prints the display result in the fixtures' "expect" shape as JSON.
#include "communication_energy_update.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const char *state_name(energy_update_state_t s)
{
    switch (s) {
    case ENERGY_UPDATE_VALID: return "valid";
    case ENERGY_UPDATE_INVALID: return "invalid";
    case ENERGY_UPDATE_STALE: return "stale";
    default: return "missing";
    }
}

static void print_value(const energy_update_value_t &v)
{
    if (v.state == ENERGY_UPDATE_VALID) std::printf("{\"state\":\"valid\",\"value\":%.17g}", v.value);
    else std::printf("{\"state\":\"%s\"}", state_name(v.state));
}

static void print_string(const char *s)
{
    std::putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') std::putchar('\\');
        std::putchar(*s);
    }
    std::putchar('"');
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    const long age = std::strtol(argv[2], nullptr, 10), timeout = std::strtol(argv[3], nullptr, 10);
    static energy_update_scratch_t scratch;
    energy_update_t u;
    const char *message;
    if (!std::strcmp(argv[1], "--none")) {
        energy_update_clear(&u);
        message = "none";
    } else {
        FILE *f = std::fopen(argv[1], "rb");
        if (!f) return 2;
        std::vector<unsigned char> bytes;
        int c;
        while ((c = std::fgetc(f)) != EOF) bytes.push_back((unsigned char)c);
        std::fclose(f);
        const bool accepted = energy_update_parse(bytes.data(), bytes.size(), &scratch, &u);
        if (accepted != u.accepted) return 3;
        message = accepted ? "accepted" : "rejected";
        if (age > timeout) energy_update_expire(&u);
    }
    std::printf("{\"message\":\"%s\",\"fields\":{", message);
    for (int i = 0; i < ENERGY_UPDATE_FIELD_COUNT; i++) {
        std::printf("%s\"%s\":", i ? "," : "", energy_update_field_key((energy_update_field_t)i));
        print_value(u.fields[i]);
    }
    std::printf("},\"consumers\":");
    if (u.consumers_state != ENERGY_UPDATE_VALID) {
        std::printf("{\"state\":\"%s\"}", state_name(u.consumers_state));
    } else {
        std::printf("{\"state\":\"valid\",\"items\":[");
        for (int i = 0; i < u.consumer_count; i++) {
            std::printf("%s{\"name\":", i ? "," : "");
            print_string(u.consumers[i].name);
            std::printf(",\"state\":\"%s\"", state_name(u.consumers[i].power.state));
            if (u.consumers[i].power.state == ENERGY_UPDATE_VALID) std::printf(",\"value\":%.17g", u.consumers[i].power.value);
            std::printf("}");
        }
        std::printf("]}");
    }
    std::printf("}\n");
    return 0;
}
