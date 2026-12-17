# Diagnostics

[← Feature index](../../README.md#feature-diagnostics) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/diagnostics.webp" width="100%" alt="A robot listens to a router with a stethoscope"></td>
    <td valign="middle"><h3>The router has a pulse. How is the patient?</h3><p>Separate Wi-Fi strength, MQTT freshness and individual signal quality. Use the read-only GMR explorer to narrow down the fault.</p></td>
  </tr>
</table>

## Follow one missing value

Start with a single symptom, such as a missing grid reading while solar still updates.

1. Check the header. The Wi-Fi icon distinguishes a lost link from an unavailable strength reading. Four signal levels use thresholds near −80, −70 and −60 dBm with hysteresis to reduce flicker.
2. Check MQTT. The badge requires a ready session and fresh Energy traffic. Even a rejected Energy message can prove the publisher is alive.
3. Open **Diagnostics / GMR**. Browse the read-only entries, open a detail and compare its value and quality with the source. Refresh before comparing two observations.
4. If only grid is invalid, check the publisher's `grid_w` value and precision. If multiple fields turned invalid together, check the entire JSON object and version. If Water alone is stale, check its subscription independently.

## When the screen itself misbehaves

Record the build revision, board revision, visible page, time since boot and whether the problem follows touch, a chart update or a restart. Capture the earliest available UART messages. Remove private topics, network names and credentials before sharing.

Logger starts before Diagnostics and System Manager. Diagnostic trouble codes (DTCs) and startup checkpoints can help locate a failure before the GUI is ready. A gap in a chart alone cannot identify a radio fault.

[Early diagnostics and DTCs](../../hmi/docs/architecture/early-diagnostics.md) · [Troubleshooting](../troubleshooting.md)

---

← [Cabinet](cabinet.md) · [Climate Lab](climate.md) →
