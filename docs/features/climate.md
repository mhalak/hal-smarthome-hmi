# Climate Lab

[← Feature index](../../README.md#feature-climate) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/climate.webp" width="100%" alt="A robot between a warm upstairs and a cold downstairs"></td>
    <td valign="middle"><h3>Upstairs has declared its own climate.</h3><p>Compare floors in Home Assistant today. The plan pairs each Heating, Cooling and Ventilation dashboard on the panel with its own Home Assistant dashboard. Your slippers can stay on.</p></td>
  </tr>
</table>

## Three dashboards, two ways to open each one

The plan is to give each system a dedicated panel view and a matching Home Assistant dashboard. Check a detail from the sofa instead of walking back to the electrical cabinet.

| System | On the HMI | In Home Assistant |
| --- | --- | --- |
| Heating | Heating dashboard | Dedicated Heating dashboard |
| Cooling | Cooling dashboard | Dedicated Cooling dashboard |
| Ventilation | Ventilation dashboard | Dedicated Ventilation dashboard |

These pairs are planned. The current Home Assistant preview covers room and floor comparisons. The screenshot below uses the synthetic two-floor example.

![Climate Lab demo showing a 0.7 degree difference between two example floors](../assets/screenshots/climate.png)

## Start with the house

Climate Lab is the companion Home Assistant frontend. You can try it without a physical panel. With an Overview configured, compare the floor averages and the 24-hour trend. Tap a floor on the house to open its map.

If upstairs reads 24 °C and downstairs reads 21 °C, the difference is 3 °C. Before adjusting anything, check how many rooms contributed on each floor. An unavailable sensor can change the average even when every other room stays steady.

## Find the room

Select a measured zone to open its history. Choose a shorter window to investigate a change, or widen it up to seven days. Tap the same zone again to close it. The distribution cards show how far rooms sit from the average. Compare the numeric deviations when the scale changes.

Live Overview deduplicates sources and leaves unavailable readings blank. The trend uses Home Assistant Recorder history. A simulated preview cannot establish whether a live sensor is reporting.

## Bring your own floor plan

Start with the [synthetic profile](../../examples/site/README.md). Keep your own geometry, masks and entity bindings private. Replace one binding at a time and check the value against Home Assistant. Preserve existing dashboard customizations when adding Overview.

[Preview steps](../getting-started.md#try-climate-lab) · [Profile and dashboard notes](../../ha/README.md) · [Test installation and rollback](../../ha/docs/deployment.md)

---

← [Cabinet](cabinet.md) · [Troubleshooting →](../troubleshooting.md)
