# HMI host preview

Renders HMI views on a development host with the real LVGL view code, so a design change can be reviewed before it reaches the panel. CI runs it as the `hmi-preview` job of the HMI reference workflow and uploads the PNGs as the `hmi-preview` artifact.

```sh
git clone --depth 1 --branch v9.3.0 https://github.com/lvgl/lvgl.git /tmp/lvgl
python hmi/preview/render.py --lvgl /tmp/lvgl --out build/preview
```

Use the LVGL version locked in `hmi/firmware/main/idf_component.yml`. It needs a C compiler (`CC`, default `cc`).

The same LVGL build runs the Settings integration test before rendering. Synthetic storage and scan responses exercise Apply, retry, Cancel, Sensors, Back and dismissal while scanning. The test drives LVGL events directly and calls the dismissal entry point used by the navigation timeout.

The Water test exercises all eight pipeline targets, a filter row, long labels, modal hit testing and live updates through stale expiry. It saves the synthetic filter popup as `water_filter.png`.

The Cabinet preview exercises branch selection, expanding the results list, search, shared popup dismissal, valid zero readings, stale values and missing inventory. It writes `cabinet.png`, `cabinet_kettle.png` and `cabinet_meter.png` from the synthetic bench fixture. It never needs a local export.

The fourth Cabinet scenario writes `cabinet_relays.png`. A virtual LVGL pointer checks row scrolling, upstream filters, relay counts, a stable diagram during drags and the shared details popup on a 60-relay branch.

Energy previews include the Energy Overview with the shared header, one image per bench scenario (`energy_0.png` to `energy_3.png`), and checked cases such as the top-right card in kW (consumers largest first, `energy_consumers_kw.png`) and in A (PHASES, `energy_phases_amps.png`) and phase load colours against a 16 A fuse (`energy_phases_over.png`). It also counts the pixels each update redraws (a pulse step, new readings, a new history point, unchanged data) against fixed budgets and checks that every partial redraw matches a full redraw of the same frame.

Limits: host rendering uses a 32-bit framebuffer instead of the RGB565 panel, and has no touch, timing or memory constraints of the device. A preview is not a firmware build or a physical check, and must not be reported as either.
