# Bounded central diagnostics â€” #73

Diagnostics is a portable platform service, with a fixed maximum of 16
active errors keyed by source/code. Reports retain first/last monotonic
timestamp, current severity and saturating occurrence count. Clear removes
the active error; capacity overflow is explicit and increments a saturating
dropped-report counter, never silently evicts another error. Status and active
errors are copied under a mutex, no I/O/callbacks under that lock. The
firmware singleton is static and never destroyed.

System Manager publishes startup and component status (registry, configuration,
graphics, communication), firmware app version, uptime, current/minimum free
heap, selected transport, source state and selected communication counters.
Polling occurs in a dedicated low-priority task, not the LVGL thread. The two
existing communication snapshots are separately serialized, not an atomic
cross-counter/source snapshot. Source loss and directory overlap report on
transitions and clear on recovery. Expected disabled transport is not an
error, and uncommissioned dynamic production configuration is explicitly
disabled. Clock failure leaves uptime unknown. Initial startup failures are
recorded before the existing fatal graphics policy where possible; vendor
internal fatal paths cannot be intercepted. No credentials or topic values
are copied. No history or equipment controls.

Host tests exercise bounded errors, repeated reports, timestamps, clear,
overflow, invalid status, stale uptime, and concurrent atomic snapshots.
Both firmware builds must verify the composition wiring. The Diagnostics page provides System health and GMR Explorer modes. The GUI reads a copied diagnostics snapshot once per refresh (at most once per second during regular updates), without taking a transport lock. System health shows component states, version, uptime, heap, selected transport/source, counters and the full bounded active error list. Explorer labels the transport source as system-wide; individual entity quality remains authoritative. The portable formatting test covers unknown metrics and a full error list. Actual heap/stack and polling timing need bench validation.

## Performance and resource metrics

The status snapshot carries a `perf` block next to the component states. Every
group has its own "known" flag and an unmeasured group is zeroed on publication,
so an absent measurement is shown as "unavailable" and never as a zero that
looks like a reading. Publication refuses only impossible combinations (an
average above its maximum, a minimum above the free size, a load above 100 %).

| Group | Source | Notes |
| --- | --- | --- |
| Display fps, refresh avg/max, worst, slow frames, frame count | `graphics_perf` (LVGL `REFR_START`/`RENDER_START`/`REFR_READY` callbacks) | A frame is a refresh cycle that rendered something, so an unchanged screen reports 0 fps; this is the real update rate, not a fixed panel rate. One-second windows; slow means longer than 33 ms. |
| Internal RAM and PSRAM free / minimum / largest block | `heap_caps_*` | Largest block shows fragmentation; PSRAM is unknown when none is mapped. |
| CPU per core, busiest task | FreeRTOS run-time statistics, delta between two one-second samples | Needs `CONFIG_FREERTOS_USE_TRACE_FACILITY` and `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS` (in `sdkconfig.defaults`). Unknown until two samples exist, when a core idle task is missing, or with more than 40 tasks. |
| Lowest stack of any task, task count | same task table | Names the task, so a stack overflow risk is attributable. |
| Last reset reason | `esp_reset_reason()` | Panic, watchdogs and brownout are distinguished. |
| Status period max | System Manager | Longest gap between two periodic publications; a blocked or starved diagnostics task shows here. |
| Update rate, age of newest signal, RTU frames/bad frames, MQTT messages/sessions/dropped | communication counters | Part of the communication group: unknown when the service is not running. |

Opening Diagnostics → System health requests detailed sampling from the
diagnostics task once per second. Leaving this view stops the request. CPU
requires two adjacent samples after opening. The internal RAM and PSRAM
largest-block walks and FreeRTOS task enumeration are skipped in normal
background updates. Free bytes, minimum free bytes and rendering counters
remain available. This avoids periodic heap walks and scheduler suspension
while the user is watching other pages. Startup heap logging is separate.

### RGB restart on ESP32-S3

The ESP-IDF 5.5.6 forced VSYNC restart starts DMA at the first bounce
buffer. An odd EOF count would otherwise leave the refill selector on the
other buffer. The firmware CMake step generates a build-local driver copy
that resets the count under the driver's spinlock. The SDK installation
stays unchanged. Review this workaround when upgrading ESP-IDF, including
the forced restart branch and buffer selection in the EOF handler.

`HMI_RGB` reports cumulative VSYNC restarts (`seq`), unexpected EOF counts
(`bad`, ignoring the first two scans) and the longest consecutive run
(`longest`). These are driver observations. Verify flicker and displacement
separately on the physical panel.

The volatile timeline in I-LOGGER uses a 32-entry internal RAM queue.
Eight places are reserved for RGB mismatches. The composition root binds
the single-panel observer before the display starts. The ISR only attempts
one lock acquisition on a mismatch. A busy or full queue increments the loss
count. It never waits for the consumer, allocates memory or prints. The
System Manager copies and releases one record at a time before formatting
it, up to eight records per diagnostics iteration. A zero serial interval
disables the producers and drain. No event records are persisted.

See the [capture procedure](../runbooks/performance_capture.md#rgb-event-timeline)
for event fields and offline correlation.

### Serial console

`CONFIG_HMI_DIAG_LOG_INTERVAL_S` (default 10 s, 5 s on the bench build, 0
disables) makes the System Manager print one line per interval with the tag
`hmi_perf`:

```
I (125000) hmi_perf: HMI_PERF up_s=120 sys=ready gfx=ready comm=ready transport=rtu source=alive fps=30.0 frame_ms=8/21/120 slow=2 frames=3600 cpu=34/12 top=lvgl:22 int_b=120000/90000/64000 psram_b=5000000/4000000/3000000 stack_min_b=412@hmi_diag tasks=17 reset=power_on period_max_ms=1003 acc=7 rej=1 hb=3 rtu_ok=11 rtu_crc=0 rtu_bad=0 mqtt_msg=0 mqtt_bad=0 mqtt_sess=0 mqtt_drop=0 gmr_fail=0 rate=2.5 age_ms=900 errs=0 drop=0
```

Fields are `key=value` without spaces inside values, `na` marks an unmeasured
value, `frame_ms` is average/maximum/worst-since-boot, memory is
free/minimum/largest bytes (e.g. `int_b=120000/90000/na` outside System health). The line is built from the same copied snapshot as
the display, so the two can never disagree. Capture it with any serial logger
and split on spaces to plot a run.

### Host tests

`test_graphics_perf.py` (windowing, idle decay, slow-frame boundary, backwards
clock), `test_task_load.py` (CPU, stack, counter wrap, missing idle task, rate),
`test_diagnostics_manager.py` (publication validation, unknown-group zeroing),
`test_diagnostics_status_model.py` (display text) and `test_diagnostics_log.py`
(serial line, worst-case length). The ESP-IDF collectors in `graphics_port.c` and
`system_manager.c` need a firmware build and bench validation of the measured
values.
