# Energy

[← Feature index](../../README.md#feature-energy) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/energy.png" width="100%" alt="A robot questions a steaming kettle"></td>
    <td valign="middle"><h3>The kettle has some explaining to do.</h3><p>Follow power between the grid, solar panels, battery and house. Switch to phase currents or tap a gap in the chart to find out what the meter actually reported.</p></td>
  </tr>
</table>

## Investigate a spike

1. Open **Energy** and select **kW**. Check the house reading and the largest reported consumers. The list comes from the publisher and can contain up to eight entries. An appliance without its own measurement cannot identify itself.
2. Check the grid direction. Positive grid power means import. Negative means export. Positive battery power means discharge, negative means charging.
3. Switch to **A** to compare L1, L2 and L3. This also switches the chart to phase currents. The panel returns to kW after restart.
4. Tap the chart title to cycle through 1, 6 and 24 hours. Each window has 48 points. A short burst can look smaller in a longer window because readings are averaged.

For example, with no battery contribution, 3.2 kW of solar production and 1.2 kW of export leave 2.0 kW for the house. Check that the meters cover the same loads before using this calculation.

![Simulated phase currents on the Energy page with A selected](../assets/screenshots/phases_amps.png)

In this separate simulator scenario L3 carries 7.4 A, while L1 and L2 carry 2.0 A and 1.5 A. The difference between the highest and lowest readings is 5.9 A.

## Did demand fall to zero?

| What you see | What it means |
| --- | --- |
| Normal equipment colour, zero and no motion | A valid measurement of zero |
| Grey, stationary source | Check whether the equipment is enabled |
| Amber OFFLINE | The source went stale. Check timing and connectivity |
| Red INVALID | Check the message format, field range and precision |
| Green ONLINE or VALID | The sampler observed recovery |

![One hour of synthetic Energy history with offline, online, invalid and valid transitions](../assets/screenshots/history_events.png)

Tap a marker or shaded region to inspect the event. Tap through grouped events if several signals changed together. A gap means there were no valid samples for that interval. The one-second sampler can miss shorter events. Until the clock synchronizes, event times use uptime.

![Event details for a simulated 47-second outage of the House signal](../assets/screenshots/history_detail.png)

This simulated outage lasted 47 seconds. The panel observed recovery but cannot determine the underlying cause.

[Chart design and checkpoint limits](../../hmi/docs/design/energy_overview_v3.md#signal-quality-on-the-live-chart) · [Energy message and HA publisher example](../../hmi/docs/architecture/energy-update-contract.md)

---

[← Getting started](../getting-started.md) · [Water](water.md) →
