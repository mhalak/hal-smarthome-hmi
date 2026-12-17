# MQTT telemetry

[← Guides](README.md) · [Detailed commissioning](../hmi/docs/runbooks/live_mqtt.md) · [Troubleshooting →](troubleshooting.md)

The live panel consumes two independent streams. A publisher such as a Home Assistant automation prepares the snapshots. Installing Climate Lab alone does not publish them.

| | Energy | Water |
| --- | --- | --- |
| Topic | Configured in Settings → Sensors → Energy topic | `hmi/water` |
| Cadence | Suggested every 5 seconds | Every 5 seconds |
| Expiry | Configured source timeout, suggested 30 seconds | 30 seconds |
| When a field is unavailable | Omit it or use null | Keep the required key and use null |
| Reference | [Energy v1](../hmi/docs/architecture/energy-update-contract.md) | [Water v1](../hmi/docs/architecture/water-update-contract.md) |

## Walk through two synthetic messages

Use an isolated test broker. Configure a dedicated read-only panel account, restrict it to the relevant topics and keep credentials private. Publish with retain disabled. The following examples are separate messages.

**Energy** on a test topic such as `example/hmi/energy`

```json
{"v":1,"pv_w":3200,"house_w":2000,"grid_w":-1200,"l1_a":0.0}
```

Expect 1.2 kW export and a valid zero on L1. No values were supplied for L2 or L3. The sender must check freshness at the meter before publishing. Repeating an old measurement can make stale data look healthy.

**Water** on `hmi/water`

```json
{"v":1,"flow_lpm":0.0,"total_m3":12.345,"today_m3":null,"month_m3":null,"year_m3":null,"mechroom_leak":false}
```

Expect zero flow, 12.345 m³ total, unavailable period values and a dry detector. Relay state is unknown. A single message expires, so continue sending fresh snapshots for a sustained preview.

## Verify the result

Check the configured Energy topic and source timeout. Confirm the Water subscription separately in the UART log. Compare an actual positive, negative or zero measurement with its source where applicable. Use host fixtures for malformed packets, outages and leak alarms.

For publisher implementation, read the [Energy schema](../shared/schemas/energy_update.v1.schema.json) and the [Water field rules](../hmi/docs/architecture/water-update-contract.md). The [architecture tour](architecture/README.md) explains how MQTT and Modbus RTU fit into the wider design.
