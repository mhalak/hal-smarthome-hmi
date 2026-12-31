# Performance capture

This runbook gives a repeatable way to measure display performance on the
Waveshare board. Use it to report numbers for the performance review
and to compare builds. Post the results as a comment on the PR or
issue that asked for them.

## What the numbers mean

The `HMI_PERF` serial line is printed every `CONFIG_HMI_DIAG_LOG_INTERVAL_S`
seconds (10 s by default, 5 s on the bench build):

- `fps` counts only refresh cycles that drew something. A static page that
  changes once per second shows about 1 fps, so on its own that is not a fault.
  The Energy page animates its flow at 10 Hz, so it should show close to 10 fps.
- `frame_ms=avg/max/worst` is the time one refresh takes, from refresh start to
  flush ready. This is the main number: 33 ms or less is smooth.
- `slow` counts refreshes over 33 ms since boot. `frames` counts all refreshes.
- `cpu=core0/core1` is the load per core in percent.
- `int_b` and `psram_b` are free/minimum-free/largest-block heap bytes.

## RGB event timeline

Capture a single boot with a nonzero `CONFIG_HMI_DIAG_LOG_INTERVAL_S`.
The panel setup line `HMI_PANEL` reports the requested geometry. At 16 MHz,
800 × 480 RGB565 uses 20 lines per bounce buffer, 16,000 pixels or 32,000
bytes per buffer. The expected count is 24 DMA EOFs per scan. Keep the
aggregate `HMI_RGB` and `HMI_PERF` lines for comparison.

The additional `HMI_EVT` records carry an enqueue order (`id`), a monotonic
end timestamp since boot (`us`), a duration (`dur_us`) and the selected
page. Use device time for correlation. UART printing can lag by seconds.
The page describes the selected view, including Settings and Zones, and
does not guarantee a completed screen update. Boot precedes selection.

| Kind | Meaning |
| --- | --- |
| page | Selected page changed. |
| slot | Actual advance in 75-second history slots (`steps`), including off-screen sampling. `utc` identifies the clock in use before any rebase. |
| rebase | First alignment of the in-memory chart to UTC, including restoration. |
| chart | Full projection or scroll update, with scroll and animation flags. |
| paint | First column and width in pixels of the trace raster update. Short paints are sampled once per second. Paints of at least 10 ms and those overlapping a captured RGB fault are retained subject to queue space. |
| refresh | Rendered LVGL refresh over 33,333 µs or the first rendered completion after another event. `seq` is the frame counter, `dur_us` covers the refresh and `render_us` sums observed render spans. Zero render time can mean no matching span. |
| nvs_history, nvs_config, nvs_record, nvs_ui | Time around the NVS set and commit attempt, requested byte count and success bit. No keys or values are recorded. Open, close, readback and independent flash activity are outside the span. |
| rgb | Unexpected EOF count after the two startup scans. `seq` is the VSYNC counter, `eof` the observed count and `expected` the driver target. |

Run the local analyzer on the private capture, for example

```sh
python hmi/scripts/rgb_timeline.py capture.log --window-ms 100
```

In the JSON context, `distance_us` is negative for work ending before the
mismatch, zero for overlap and positive for work starting afterwards.
Use `--window-ms 0` for overlap only. An event ID gap suggests missing
UART records. `HMI_EVT_LOSS` reports cumulative device queue drops, including
ISR contention. Check the change in `HMI_RGB bad` between matching scan
sequences as well. A partial capture can miss losses and pending records.
Record visible glitches independently. Time proximity cannot establish
causation, and a clean count cannot certify the pixels on the panel.

For Energy checkpoints, compare the first full initialization separately from
at least three later checkpoints. Group the `nvs_history` writes up to and
including the final 32-byte index. Check the commit result and sum the
requested bytes. This counts application payload. It excludes NVS metadata,
erase operations and pauses between writes. Use the same panel settings and
source cadence, and record visible artifacts independently of DMA mismatches.

## Interval detail (`HMI_PERF_DETAIL`)

Each `HMI_PERF` line is followed by an `HMI_PERF_DETAIL` line (#114) for the same window:

- `ivl_n` is the number of completion-to-completion intervals of rendered refreshes. A repeated
  scan of identical content is not a refresh and is not counted.
- `ivl_us=p50/p95/p99/max` are nearest-rank percentiles on 1 ms bins (the upper bin edge, never above
  the exact `max`).
- `ivl_over` counts intervals of 100 ms or more (the overflow bin). `idle_gaps` counts gaps of 1 s or
  more; they are not interval samples, so idle periods and page changes do not distort the percentiles.
- `ihist=bin:count,...` is the sparse histogram (`-` when empty, `na` when unmeasured).

Work counters and spans follow on the same line. All values are deltas of the log window, so the first
line after boot also holds the startup work:

- `ui_cb` animation timer callbacks (including early returns), `ui_draw` flow draws (one per clip),
  `ui_phase` distinct pulse phases drawn, `ui_rect` requested invalidation rectangles before LVGL merges
  them, `ui_area` their summed pixels (an upper bound: overlaps count twice), `ui_full` whole-body
  invalidations, `ui_chart` chart draw passes, `ui_skip` drawing primitives skipped because they were
  off the clip area (#117). A callback count is work done, never visible FPS.
  `ui=na` means the build has no counters (`CONFIG_HMI_UI_PERF_COUNTERS`, on in the bench and hwtest
  variants, off in live and production).
- `render_us`, `flush_us`, `wait_us` come from public LVGL display events (render start to render ready,
  flush start to finish, flush wait start to finish). `gmr_us`, `hadd_us`, `hview_us` (history
  aggregation), `henc_us` (history encoding) and `apply_us` (UI apply) are timed on the LVGL task.
  Each is `sum_us/count/max_us`; `max_us` is the maximum since boot. `na` means never observed: it is
  not zero. Elapsed time is not exclusive CPU cost. Whether the LVGL adapter delivers the flush events
  is unverified on hardware.

Mark each scenario by adding a line `SCENARIO <name>` to the capture (for example `SCENARIO energy_kw`),
then summarize. Windows of one scenario are combined as histograms before percentiles are computed:

    python3 hmi/scripts/perf_capture_summary.py capture.txt [--json]

The summary also reports malformed lines, reboots, gaps, counter resets and unmeasured windows.
Do not average per-window percentiles. Raw captures stay private.

## Capture

For every build, record:

1. Commit SHA, variant (`live`, `bench`) and these `sdkconfig` lines:
   `CONFIG_COMPILER_OPTIMIZATION_*`, `CONFIG_LV_DEF_REFR_PERIOD`,
   `CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT`, `CONFIG_LV_DRAW_SW_ASM_*`,
   `CONFIG_SPIRAM_SPEED_*`, `CONFIG_ESP32S3_DATA_CACHE_*`, `CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS`
   (100 ms base, 25 ms live). Record the effective display timer separately.
   Only live at 25 ms sets it to 5 ms before the adapter starts. The LVGL
   default stays at 33 ms for input and other timers. This affects display
   refresh on all live pages, so check idle CPU, touch and static pages too.
   Use a fresh sdkconfig for live builds. For rollback set
   CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS=100 in the resolved configuration
   and rebuild to restore 10 Hz and the default display timer.
2. Let it run 60 s after boot without touching it, then 60 s on each page:
   - Energy in kW, then Energy in A;
   - Diagnostics;
   - every other enabled page;
   - 30 s of swiping between pages.
3. Paste all `HMI_PERF` lines with a note of which page was shown, and a photo
   of the Diagnostics page (it also shows the busiest task and the lowest
   stack).
4. Note anything visible: stutter, tearing, slow touch response, flicker.

## Comparison builds

These are local builds for measurement only. Do not commit their settings.
Change one thing at a time from the same commit and repeat the Energy (kW) and
Diagnostics captures:

| Build | Change |
|---|---|
| A | Baseline, as merged |
| B | `CONFIG_COMPILER_OPTIMIZATION_PERF=y` |
| C | B plus `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT=y` |
| D | C plus the LVGL draw buffer in internal RAM: in `graphics_port.c`, `display_config.profile.use_psram=false` (check `int_b` stays healthy, and that Wi-Fi still connects) |
| E | C with the Energy flow animation timer disabled (skip `lv_timer_create(animate_flow,...)`), to separate animation cost from rendering cost |
| F | `main` at `7aac830` with `CONFIG_HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT=y`, now the default (two framebuffers, only redrawn areas synced). Also watch for tearing, flicker and stale areas, and note whether the periodic blink changes |

Report for each: `fps`, `frame_ms`, `cpu`, `int_b` minimum, and whether the
board booted and Wi-Fi and MQTT connected. A build that does not boot is a
result too: record the serial output and restore the last working image.

### Sampling overhead (#120)

With GUI counters enabled, each reporting window includes four HMI_SAMPLE
lines. Compare the peak end time at_us (boot microseconds modulo 2^32) with
long intervals in the same HMI_PERF_DETAIL window. Count n=0 means unavailable.
The tasks span includes the nested FreeRTOS state copy. Internal and PSRAM
spans time the respective largest-block queries. Do not add overlapping spans.
Keep status, fault, climate and task sampling unchanged until hardware traces
show consistent timing correlation. A shared reporting window alone cannot
establish causation.

Run `python hmi/scripts/perf_capture_summary.py capture.txt --timeline` for JSON
with one entry per detail window in each scenario. Compare `max_us` (longest
frame interval) and `ui_chart` (chart draws) with each sampling operation's
peak and end timestamp. A chart draw alone does not identify a history rollover.
Use a steady scenario and verify slot changes separately for #143.

Only records between a valid HMI_PERF and its matching HMI_PERF_DETAIL with
the same known uptime are attached. A missing operation is omitted, while
zero samples or a duplicate operation give null. A timestamp of zero is valid
at wrap. An unmeasured window has null interval and chart fields. This mode
counts HMI_SAMPLE lines too. Without it, the summary retains its existing schema.
