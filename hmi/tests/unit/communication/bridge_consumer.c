/* Compiled as C99 to prove the bridge headers are usable by the existing C code. */
#include <math.h>
#include <string.h>
#include "communication_adapter_c.h"
#include "communication_gmr.h"

int bridge_consumer_ok(const comm_mapping_t *mapping)
{
    gmr_t *registry = gmr_create(8);
    comm_config_t c = {COMM_TRANSPORT_MQTT, mapping, 10000, registry};
    comm_live_data_t d;
    if (!registry || comm_gmr_register_mapping(registry, mapping, 1) != GMR_OK) return 0;
    if (comm_adapter_set_rtu_manifest_mailbox_base(-1) != COMM_OK) return 0;
    if (comm_adapter_start(&c, 0) != COMM_OK) return 0;
    comm_adapter_snapshot(0, &d);
    int ok = d.count > 0 && d.source == COMM_SOURCE_NO_DATA && d.signals[0].state == COMM_STATE_MISSING &&
             isnan(d.signals[0].value) && strlen(d.signals[0].id) > 0;
    comm_adapter_tick(1);
    comm_adapter_stop(0);
    gmr_destroy(registry);
    return ok;
}
