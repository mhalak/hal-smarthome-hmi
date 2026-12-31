#pragma once
#include <cmath>
#include "communication_types.h"
enum FxKind { FX_MQTT, FX_RTU, FX_EXPECT };
struct FxEntry {
    FxKind kind; uint32_t t_ms;
    const char *topic, *payload;                 // FX_MQTT
    int fc, address, reg_count; uint16_t regs[16]; // FX_RTU
    comm_source_state_t source; comm_signal_state_t state[COMM_MAX_SIGNALS]; double value[COMM_MAX_SIGNALS]; // FX_EXPECT
};
struct FxFixture { const char *name; uint32_t heartbeat_timeout_ms; int entry_count; const FxEntry *entries; };
extern const FxFixture fx_fixtures[];
extern const int FX_FIXTURE_COUNT;
struct FxEnergyBank {
    uint16_t words[30];
    double expected[15];
    uint16_t extended[122];
    size_t size;
    uint8_t payload[2048];
};
extern const FxEnergyBank fx_energy[];
extern const uint16_t fx_utc[8];
extern const int FX_ENERGY_COUNT;
const comm_mapping_t *fx_mapping();
int fx_check_production(const comm_mapping_t *m);

#include "gmr.h"
// A fresh registry holding the mapping's entities (what the application's bootstrap provides).
// Owned by the test process. Mappings that cannot be registered leave the registry partly filled.
gmr_t *fx_registry(const comm_mapping_t *m);

// Registry operations parity fixture (shared/fixtures/communication/v1/registry_ops_parity.json): the same steps run
// through the mapped Modbus RTU operations and the MQTT named operations.
enum PxResult { PX_OK, PX_RANGE, PX_UNAVAILABLE, PX_DENIED, PX_UNKNOWN };
struct PxEntity { const char *name; gmr_type_t type; bool has_range; double min, max; bool writable;
                  int address, words; gmr_wire_t wire; gmr_word_order_t order; int decimals; };
struct PxStep { int op; /* 0 set, 1 read */ int entity; /* -1: not registered */ int address; const char *text;
                int reg_count; uint16_t regs[4]; PxResult result; };
extern const PxEntity px_entities[];
extern const int PX_ENTITY_COUNT;
extern const PxStep px_steps[];
extern const int PX_STEP_COUNT;
extern const char *px_prefix;

// Staged manifest delivery fixture (shared/fixtures/communication/v1/manifest_delivery.json, #71).
struct MwStep { int session; int kind; /* 0 transport frame, 1 owner step */ const char *topic; const char *payload;
                int status; /* owner: 0 = activated */ const char *reply; };
struct MwSession { const char *name; unsigned revision_floor; const char *body; size_t body_len; };
struct MwFrame { const char *topic; const char *payload; const char *reply; bool session_open; };
struct MwBody { const char *name; const char *text; size_t length; bool valid; };
extern const MwSession mw_sessions[];
extern const int MW_SESSION_COUNT;
extern const MwStep mw_steps[];
extern const int MW_STEP_COUNT;
extern const MwFrame mw_frames[];
extern const int MW_FRAME_COUNT;
extern const MwBody mw_bodies[];
extern const int MW_BODY_COUNT;
extern const unsigned mw_principal;
