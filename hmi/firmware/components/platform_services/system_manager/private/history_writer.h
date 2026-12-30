#ifndef HISTORY_WRITER_H
#define HISTORY_WRITER_H
/* Saved energy chart history (#100): one paged snapshot on the dedicated history
 * partition, loaded and saved by a low-priority task, so the LVGL thread
 * never waits for flash. Private to the composition root. */
#include "product_ui.h"
#include <stdbool.h>
/* Serialized boot. Starts the reader/writer task; false leaves the chart in
 * RAM only. Returns the port to bind to the GUI (also on failure: it then
 * reports nothing saved and drops saves). */
const product_energy_history_port_t *history_writer_start(bool (*utc_ms)(void *context,int64_t *out));
#endif
