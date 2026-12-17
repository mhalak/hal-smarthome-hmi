# Getting started

[← Guides](README.md) · [Build options](known_limitations.md) · [Next up — MQTT](telemetry.md)

Choose the panel preview for firmware artwork or Climate Lab for an interactive browser demo. Both start from the repository root in a clean checkout. Neither requires a broker.

## Preview the panel

The target is the [Waveshare ESP32-S3-Touch-LCD-7](https://docs.waveshare.com/ESP32-S3-Touch-LCD-7), an 800 × 480 capacitive touchscreen running ESP-IDF and LVGL. A host computer can render the views without the board.

On a development machine with Git, Python 3 and a C compiler, use an unused checkout path for LVGL.

```sh
git clone --depth 1 --branch v9.3.0 https://github.com/lvgl/lvgl.git /tmp/lvgl
python hmi/preview/render.py --lvgl /tmp/lvgl --out build/preview
```

Open `build/preview/energy_0.png` and compare it with `energy_phases_amps.png`. Check the labels and chart units. If you prefer to skip compilation, download the **hmi-preview** artifact from a successful [HMI reference CI run](https://github.com/mhalak/hal-smarthome-hmi/actions) for your revision.

The [renderer](../hmi/preview/README.md) compares partial redraws with full frames. The physical screen still needs checks for touch alignment, flicker, timing and restarts.

## Try Climate Lab

Use the bundled example explicitly to keep private settings out of the preview.

```sh
python tools/build_ha.py --site examples/site
python -m http.server 8080 --bind 127.0.0.1 --directory dist
```

Open [the local preview](http://127.0.0.1:8080/preview.html). Select a measured room and tap it again to close the details. Stop the server with Ctrl+C. The browser preview uses simulated values. Live history requires an authenticated Home Assistant instance with Recorder data.

For a test deployment, follow the [installation and rollback guide](../ha/docs/deployment.md). The archive is `dist/ha-frontend.zip`. Only the frontend module belongs in the publicly served resource directory. Keep private geometry and bindings in protected configuration.

## Prepare a panel

1. Confirm the board revision and select the firmware variant. **bench** exercises synthetic scenarios, **hwtest** supports hardware checks and **live** expects telemetry. See the [page table](../hmi/README.md#dashboard-availability).
2. Record the source commit, build result and artifact digest. Preserve a recoverable working image and private configuration backup before changing the device.
3. For live use, start with the [publisher checklist](telemetry.md). Review the [commissioning runbook](../hmi/docs/runbooks/live_mqtt.md) for the applicable configuration and USB procedure.
4. After an authorized installation, verify cold boot, stable display and touch separately. Select each available page. In the current UI, AUTO targets Energy. MANUAL lets you browse until the configured timeout.
5. Compare the panel with the upstream values and units. If a number looks wrong, capture its quality and timestamp before changing settings.

The robot accepts screenshots as evidence. Hardware sign-off takes a little more paperwork.
