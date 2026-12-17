# What works today

[← Guides](README.md) · [Getting started](getting-started.md) · [Development notes](changelog.md)

A visible dashboard can exist before its installation data is available. The feature illustrations are cartoons. Use the [LVGL preview](../hmi/preview/README.md) for actual rendered layouts.

| Feature | Available in this preview | Boundary |
| --- | --- | --- |
| [Energy](features/energy.md) | Live MQTT readings, phase currents, chart history and quality events | The publisher supplies measurements. The panel cannot identify unmetered appliances |
| [Water](features/water.md) | Live meter, leak detector, optional valve feedback, filters and softener | No valve commands or service writes |
| [Cabinet](features/cabinet.md) | Search, type filters, branch and meter details with bench examples | The live page can start without an inventory. No switching |
| Heating and VRF | Optional firmware pages | Disabled by default. Live equipment control remains outside this preview |
| [Climate Lab](features/climate.md) | Separate Home Assistant frontend, site profiles, room details and Overview | Live history depends on Recorder and the configured entities. Dedicated HMI and Home Assistant pairs for Heating, Cooling and Ventilation are planned |

## Water maintenance

The intended next step is a durable service record in Home Assistant. A filter change should remain visible after a panel reboot or replacement. The current Water v1 message carries no service records.

| Proposed addition | Data needed before the panel can display it reliably |
| --- | --- |
| Filter change history | Durable replacement records in addition to the current usage and limits |
| Leak protection history | Time and reason for closure, command result and independent position feedback |
| Softener refill history | Service records beyond the latest refill age and salt total |
| Consumption trends | Historical readings with explicit units and period boundaries |

These are plans. No service reset, persistent maintenance log or softener integration is implied by the illustration.

## Physical verification

A host render cannot establish screen stability, touch accuracy or recovery from power loss. Record any intermittent chart stutter separately from whole-screen flicker or displacement. Include the build revision and timing in the [diagnostic report](troubleshooting.md#report-a-problem).
