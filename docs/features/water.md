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

The **SIMULATION - NOT LIVE** banner matters here. Moving highlights follow positive metered flow along the blue pipe. A live relay OFF or confirmed closed position turns the downstream pipe, equipment and captions grey. Grey represents the supply setting. It does not measure pressure or prove valve travel. A positive reading during shutoff stays visible with a red warning.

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

The optional relay reports on or off. Confirming valve travel requires independent position feedback. The standard builds are read-only. The [commissioned profile](../../hmi/docs/architecture/gateway-relay.md) shows protection, gateway status and physical reset eligibility separately. **Disarmed** can coexist with a locked gateway. Unknown or expired telemetry blocks control.

With protection **Armed**, the only panel action is **DISARM**. Hold for five seconds to request disarm and automatic opening. A wet or unknown detector, missing permission or incomplete safety data disables the action. The physical reset remains independent.

Keep your finger on the button until the countdown ends. Lifting your finger cancels the request immediately and the blue outline recedes. If you press again, the outline continues from its current position while the countdown starts a fresh five-second hold. Sliding off the button or losing contact clears the outline immediately.

The controller checks the gesture and the relay feedback. The panel requires both a matching confirmation and current Water telemetry. A timeout does not tell you the physical valve position.

With protection **Disarmed**, the popup shows one action based on relay feedback. Relay ON offers a red **Close** button and relay OFF offers a green **Open** button. Unknown relay state hides the action. The button darkens during touch and is disabled while confirmation is pending. The relay row continues to show the reported state. A manual OFF leaves the gateway locked and protection disarmed. The controller authorizes ON only for that confirmed manual lock and safe current readings. A leak cancels manual control. Unknown protection hides both actions. A result requires a matching controller response and fresh Water telemetry. Relay feedback alone does not establish physical travel.

## When Water stops updating

Look for a new non-retained snapshot on `hmi/water` every five seconds. After 15 seconds or link loss, motion stops and control is disabled. The panel may keep last numeric readings for up to 60 seconds. A malformed complete snapshot also clears the readings.

[Water v1 contract and sample](../../hmi/docs/architecture/water-update-contract.md) · [UART checks](../../hmi/docs/runbooks/live_mqtt.md#water-subscription-and-troubleshooting) · [Maintenance plans](../known_limitations.md#water-maintenance)

---

← [Energy](energy.md) · [Cabinet](cabinet.md) →
