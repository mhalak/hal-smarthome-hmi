# SmartHome HMI

[Product guides](../docs/README.md) · [Panel setup](../docs/getting-started.md#prepare-a-panel) · [Troubleshooting](../docs/troubleshooting.md)

The cabinet touchscreen runs ESP-IDF and LVGL on a Waveshare ESP32-S3-Touch-LCD-7 (800 × 480). Start with the [host preview](preview/README.md) to review the UI without flashing a panel.

## Dashboard availability

The [central Modbus register map](docs/architecture/modbus-register-map.md) lists the planned ranges, field layouts and reserved space for all dashboards.

| Firmware defaults | Pages in navigation order |
| --- | --- |
| Base configuration | Energy, Cabinet, Diagnostics |
| [Live configuration](firmware/sdkconfig.live.defaults) | Energy, Water, Cabinet, Diagnostics |

Diagnostics is an [internal panel development tool](../docs/development/panel-diagnostics.md). The Wi-Fi indicator measures the panel’s own connection.

Heating and VRF are disabled by default. Page availability is set at build time. If Water is missing from navigation, check the build configuration before troubleshooting MQTT.

## Reading the live panel

- **Energy** — Grey, stationary equipment can be disabled in settings. A valid zero keeps its normal colour. Tap the chart title to change the time window or tap a shaded interval to inspect signal quality. See the [Energy layout](docs/design/energy_overview_v3.md) and [Energy payload](docs/architecture/energy-update-contract.md).
- **Water** — Flow, cumulative volume, period totals and the mechanical-room leak detector come from a [separate snapshot](docs/architecture/water-update-contract.md). The optional relay reading cannot confirm the physical valve position.
- **Connectivity** — Wi-Fi bars indicate signal strength. The MQTT badge depends on session readiness and Energy freshness. Check Water separately using the [live MQTT guide](docs/runbooks/live_mqtt.md).

## Working on the firmware

Use the [V4 architecture](docs/architecture/layered-software-architecture.md) for dependency rules and the [component map](firmware/components/README.md) for current implementation paths and migration exceptions.

From the repository root, check documentation references, component boundaries and host behaviour with these commands.

```sh
python tools/validate_hmi.py
python tools/check_architecture.py
python -m unittest discover -s hmi/tests/unit
```

Firmware builds and physical panel checks are separate steps. See the [repository working agreement](../AGENTS.md) for validation and deployment requirements.
