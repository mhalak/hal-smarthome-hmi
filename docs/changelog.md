# Development notes

[← Guides](README.md) · [Full history](https://github.com/mhalak/hal-smarthome-hmi/commits/main/)

These notes describe changes in source. Check the revision installed on your own panel before troubleshooting a feature.

## Panel

- [Wi-Fi strength and link loss](https://github.com/mhalak/hal-smarthome-hmi/pull/145) — the header separates signal strength from MQTT freshness.
- [Illustrated navigation](https://github.com/mhalak/hal-smarthome-hmi/pull/144) — Energy keeps a fixed layout as equipment availability changes.
- [Live Water and native panel rendering](https://github.com/mhalak/hal-smarthome-hmi/pull/142) — Water receives snapshots independently. Energy uses the native panel resolution with aspect compensation.
- [Energy quality events](https://github.com/mhalak/hal-smarthome-hmi/pull/141) — tap chart markers to inspect outages, invalid samples and recovery.

## Home Assistant

[Archived Climate Lab development notes](https://github.com/mhalak/hal-smarthome-hmi/blob/32831d7277a0a8f684c9e37d9b0b1d3cdfb5330a/ha/README.md) cover room selection, distribution scales, shared floor geometry, Overview and site profiles. The frontend is maintained separately.
