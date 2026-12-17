# Water

[← Feature index](../../README.md#feature-water) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/water.webp" width="100%" alt="A robot shelters under a dripping tap"></td>
    <td valign="middle"><h3>The drip has requested anonymity.</h3><p>Read flow, consumption and leak status independently. A silent meter, a dry detector and a closed valve are three different claims.</p></td>
  </tr>
</table>

## Inside the simulator

![Synthetic Water screen with the pipe layout, flow, filters, leak sensors and maintenance examples](../assets/screenshots/water.png)

The **SIMULATION - NOT LIVE** banner matters here. The bench scenario illustrates filter life, service records, multiple detectors and equipment states. Live Water v1 supplies meter readings, period totals, one detector and optional relay state. It cannot confirm valve position.

## Read the meter

Open **Water** on the live build. Flow is measured in litres per minute. The cumulative total and day, month and year counters use cubic metres. A steady 2 L/min for ten minutes adds 20 litres, or 0.020 m³. A period counter can be partial if collection began mid-period.

Home Assistant supplies the calendar boundaries. The panel replaces the entire snapshot on each accepted update. A null monthly value clears that counter while the other valid values remain visible.

## Check the detector separately

- **Dry** describes the mechanical-room detector at the time of the reading. Other rooms can have separate detectors.
- **Wet** means the detector reported water. The snapshot does not explain the cause or confirm a protective action.
- **Unknown** means the panel cannot establish the state. Check freshness before drawing conclusions.

The optional relay reports on or off. Confirming valve travel requires independent position feedback. The HMI sends no valve commands.

## When Water stops updating

Look for a new non-retained snapshot on `hmi/water` every five seconds. At 30 seconds without a valid replacement the panel clears the readings. Losing the link invalidates them immediately. A malformed complete snapshot also clears the readings.

[Water v1 contract and sample](../../hmi/docs/architecture/water-update-contract.md) · [UART checks](../../hmi/docs/runbooks/live_mqtt.md#water-subscription-and-troubleshooting) · [Maintenance plans](../known_limitations.md#water-maintenance)

---

← [Energy](energy.md) · [Cabinet](cabinet.md) →
