# Cabinet

[← Feature index](../../README.md#feature-cabinet) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/cabinet-monster.webp" width="100%" alt="A tiny robot tames a towering electrical cabinet with breaker teeth and cable tentacles using the touchscreen"></td>
    <td valign="middle"><h3>Tame the beast behind the door.</h3><p>It has a hundred teeth, a thousand cable tentacles and one weakness. You can search it. Use the HMI to trace a circuit from a familiar appliance back to its breaker and meter.</p></td>
  </tr>
</table>

## Find a circuit

1. Open **Cabinet** and check the banner. **SIMULATION - NOT LIVE** identifies example data. The bench inventory is suitable for learning the interface.
2. Search by ID or name. Cycle the type filter if the list is long. Clear the query and broaden the filter if a result disappears.
3. Select an asset. Follow the available branch links to related equipment and inspect the meter details where present.
4. Go back to the previous asset to follow another branch. If a reading is missing, check the inventory association and measurement source.

![Cabinet simulator with the synthetic BENCH v1 inventory](../assets/screenshots/cabinet.png)

## The case of the suspicious kettle

In the simulator, search for **X150A** and select the kitchen kettle. The inventory traces it through relay **R150**, meter **M 1**, breaker **B 2** and **FID 1** back to phase **L1**.

![X150A selected in the synthetic cabinet with its branch and shared meter](../assets/screenshots/kettle.png)

The coffee machine on **X150** shares that meter. The reading narrows the search to the kitchen branch. The kettle has an accomplice, and both are asking for a lawyer.

## What a result proves

A matching label tells you which record the interface found. A branch link describes the supplied topology. A meter value applies to its measurement boundary. Several downstream circuits may share that meter.

The page is read-only. MANUAL refers to navigation. A diagram or zero reading cannot establish electrical isolation. A complete live site inventory remains installation work.

[Cabinet view implementation](../../hmi/firmware/components/application/cabinet/cabinet_overview.c) · [Current scope](../known_limitations.md)

---

← [Water](water.md) · [Climate Lab](climate.md) →
