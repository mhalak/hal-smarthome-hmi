# Cabinet

[← Feature index](../../README.md#feature-cabinet) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/cabinet-monster.webp" width="100%" alt="A tiny robot tames a towering electrical cabinet with breaker teeth and cable tentacles using the touchscreen"></td>
    <td valign="middle"><h3>Tame the beast behind the door.</h3><p>It has a hundred teeth, a thousand cable tentacles and one weakness. You can search it. Use the HMI to trace a circuit from a familiar appliance back to its breaker and meter.</p></td>
  </tr>
</table>

## Find a circuit

To refresh an installed inventory, see the [one-file USB update](../../hmi/docs/runbooks/electrical_cabinet_bench.md#one-file-update)
and [Cabinet JSON v1 field reference](../../hmi/docs/architecture/cabinet-json-v1.md).

1. Check the footer. **SIMULATION - NOT LIVE** identifies the bench examples. A private inventory shows its export date and a warning count.
2. Search by ID, name or room. In a private inventory you can omit Croatian accents and address separators. Narrow the results with **All types** or **All rooms**. Tap the warning count to review flagged records.
3. Drag the single list up or down. It settles on rows. **Expand** shows eight rows instead of five. **Graph** restores the diagram. Select any row to trace its complete path.
4. Tap a documented phase, RCD or breaker to list every recorded output behind it. This clears earlier search, type and room constraints. You can also start with **All branches**. The cross clears just the branch. **Reset** clears all filters.
5. Hold a component for the shared details popup, or tap the load or Modbus board. Close with the cross or tap outside.

![Cabinet simulator with the synthetic BENCH v1 inventory](../assets/screenshots/cabinet.png)

## Trace a branch

The horizontal line traces the power path. The smaller purple wire links the Modbus output to the relay. The diagram stays still while the list scrolls. A branch selection keeps the shared upstream path and dims the unselected components until you choose an output.

![The synthetic 60-relay branch with the Modbus board beside the selected relay](../assets/screenshots/cabinet-relays.png)

**Phase 1/3** means one of three documented RCDs on the phase is shown. **RCD 1/6** means one of six distinct breakers is shown. **Relay 1/60** means one of 60 documented relays on the breaker is shown. The numerator counts the visible child. These totals use the full inventory even while searching. The list includes spare and direct outputs, so its count can differ from the relay count.

A grey **?** reserves a place for an undocumented phase, RCD or breaker. Dashed links mark gaps. Explicitly inapplicable stages and signal-only rows omit those components. A documented power supply appears before the relay or load. A shared module or matching voltage cannot establish a shared supply. The export only describes documented paths and cannot establish electrical isolation.

## The case of the suspicious kettle

In the simulator, search for **X150A** and select the kitchen kettle. The inventory traces it through relay **R150**, meter **M 1**, breaker **B 2** and **FID 1** back to phase **L1**. Tap **M 1** to see power, voltage, current and energy. Select **R150** in the list and tap **Next path** to cycle between loads.

![X150A selected in the synthetic cabinet with its branch and shared meter](../assets/screenshots/kettle.png)

The coffee machine on **X150** shares that meter. The reading narrows the search to the kitchen branch. The kettle has an accomplice, and both are asking for a lawyer.

## What a result proves

Solid links show documented connections. Dashed links identify assignments or uncertain segments. An address-only record cannot identify a load. The [private import](../../hmi/docs/runbooks/electrical_cabinet_bench.md) contains static records. Actual readings require a telemetry source. Several downstream circuits may share one meter.

The page is read-only. MANUAL refers to navigation. A diagram or zero reading cannot establish electrical isolation. A complete live site inventory remains installation work.

[Cabinet view implementation](../../hmi/firmware/components/application/cabinet/cabinet_overview.c) · [Current scope](../known_limitations.md)

---

← [Water](water.md) · [Guides](../README.md) →
