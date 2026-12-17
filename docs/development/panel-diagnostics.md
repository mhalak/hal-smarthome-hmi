# Internal panel diagnostics

[Contributor guides](../README.md#for-contributors) · [Architecture](../architecture/README.md)

Use Diagnostics to develop and debug features on the HMI. The page exposes the panel’s internal state through the read-only GMR explorer. The Wi-Fi indicator reports the signal received by this ESP32 station. It cannot measure wireless coverage elsewhere in the house.

## Follow one missing value

Start with a single symptom, such as a missing grid reading while solar still updates.

1. Check the header. The Wi-Fi icon distinguishes a lost link from an unavailable strength reading. Four signal levels use thresholds near −80, −70 and −60 dBm with hysteresis to reduce flicker.
2. Check MQTT. The badge requires a ready session and fresh Energy traffic. Even a rejected Energy message can prove the publisher is alive.
3. Open **Diagnostics / GMR**. Browse the read-only entries, open a detail and compare its value and quality with the source. Refresh before comparing two observations.
4. If only grid is invalid, check the publisher's `grid_w` value and precision. If multiple fields turned invalid together, check the entire JSON object and version. If Water alone is stale, check its subscription independently.

## When the screen itself misbehaves

Record the build revision, board revision, visible page, time since boot and whether the problem follows touch, a chart update or a restart. Capture the earliest available UART messages. Remove private topics, network names and credentials before sharing.

Logger starts before Diagnostics and System Manager. Diagnostic trouble codes (DTCs) and startup checkpoints can help locate a failure before the GUI is ready. A gap in a chart alone cannot identify a fault in the panel’s radio.

[Early diagnostics and DTCs](../../hmi/docs/architecture/early-diagnostics.md) · [Troubleshooting](../troubleshooting.md)
