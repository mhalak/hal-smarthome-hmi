# Troubleshooting

[← Guides](README.md) · [MQTT checks](telemetry.md)

## Start with the smallest symptom

| Symptom | First check | Then |
| --- | --- | --- |
| Wi-Fi bars but no MQTT badge | Check broker session and Energy topic | Compare publish interval with source timeout |
| Green MQTT badge, invalid Energy | Check JSON version and unknown keys | Compare field precision with the [Energy rules](../hmi/docs/architecture/energy-update-contract.md) |
| The graph drops or breaks | Tap the marker or shading | Compare a measured zero with a [quality event](features/energy.md) |
| Water tab missing | Confirm the live build and Water flag | Changing broker settings cannot add a compiled-out page |
| Water visible but stale | Check the separate subscription | [Read the UART acceptance count](../hmi/docs/runbooks/live_mqtt.md#water-subscription-and-troubleshooting) |
| Cabinet has no circuits | Check whether an inventory is available | Clear search and select All types |
| Panel returns to Energy | Check AUTO and the MANUAL timeout | If the boot sequence repeats, collect startup logs |
| Climate Lab preview works but live history is blank | Verify the entity and selected time window | Check Recorder coverage and dashboard bindings |
| Browser still shows the old card | Check the resource URL and revision | Follow the [deployment guide](../ha/docs/deployment.md) |

The Wi-Fi bars describe reception at the panel. For firmware investigation, see [internal panel diagnostics](development/panel-diagnostics.md).

## Report a problem

Use [GitHub issues](https://github.com/mhalak/hal-smarthome-hmi/issues) for reproducible product bugs. Include the smallest example that shows the problem.

```text
Product and commit
Build variant and board revision, or HA and browser versions
Screen and exact steps
Expected result
Observed result and frequency
Time since boot and time of last known good reading
Redacted log excerpt or synthetic payload
```

Remove credentials, device IDs, private floor plans and real topic maps. Follow the [security policy](../SECURITY.md) for vulnerabilities.
