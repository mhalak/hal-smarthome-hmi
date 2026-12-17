# Climate Lab

[← Feature index](../../README.md#feature-climate) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/climate.webp" width="100%" alt="A robot between a warm upstairs and a cold downstairs"></td>
    <td valign="middle"><h3>Upstairs has declared its own climate.</h3><p>Compare floors in Home Assistant, then open a room to see when the temperatures started to drift apart.</p></td>
  </tr>
</table>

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

← [Diagnostics](diagnostics.md) · [Troubleshooting →](../troubleshooting.md)
