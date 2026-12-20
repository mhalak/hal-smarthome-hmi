# Water

[← Feature index](../../README.md#feature-water) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/water.webp" width="100%" alt="A robot shelters under a dripping tap"></td>
    <td valign="middle"><h3>The drip has requested anonymity.</h3><p>Read flow, consumption and leak status independently. A silent meter, a dry detector and a closed valve are three different claims.</p></td>
  </tr>
</table>

## Inside the simulator

![Synthetic Water screen with the pipe layout, filter limits, leak sensor and softener status](../assets/screenshots/water.png)

The **SIMULATION - NOT LIVE** banner matters here. The example shows the downstream pipe in grey after a confirmed valve closure with no flow. Only physical feedback can confirm this state. Positive flow with closed feedback produces a red warning.

## Disarm from the valve popup

On the live Water screen, select **Valve** and hold **Hold to Disarm** until **Request queued** appears (about five seconds). Keep your finger on the button. Releasing early or sliding away cancels. The button requires fresh water telemetry, relay OFF, dry detector and measured zero flow. If it asks you to retry, check the broker connection and time synchronization.

The panel sends only the button gesture. The controller checks protection and decides whether to open. **Request queued** does not confirm delivery or opening. Watch the relay feedback and verify physical position independently. See the [button contract](../../hmi/docs/architecture/water-update-contract.md#panel-button-v1).

## Inspect a component

Tap any pipe element or filter row. The popup updates with the overview. Tap the cross or outside the card to close it. A leak warning stays visible even when the list of sensors scrolls.

![Example of a filter over its litre limit with normal age](../assets/screenshots/water-filter.png)

Check **Filtered** and **Age** separately. In this example the cartridge has passed its 5,000 L limit, while 108 days remain on the time limit. The dashboard bar uses the higher supplied percentage. Yellow starts at 80%, orange at 95% and red at 100%. A star marks incomplete data. Missing readings appear as dashes.

The softener popup shows available salt, refill and regeneration data. **Replace filter** and **Add 20 kg salt** are disabled until service events are connected. They cannot change counters or operate equipment.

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
