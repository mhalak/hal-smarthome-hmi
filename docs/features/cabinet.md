# Cabinet

[← Feature index](../../README.md#feature-cabinet) · [All guides](../README.md)

<table>
  <tr>
    <td width="32%"><img src="../assets/illustrations/cabinet.webp" width="100%" alt="A robot wrestles with a roll of cabinet labels"></td>
    <td valign="middle"><h3>Somewhere, a label maker is feeling threatened.</h3><p>Search the electrical inventory and follow a branch to its meter. Check the source banner before trusting a familiar-looking label.</p></td>
  </tr>
</table>

## Find a circuit

1. Open **Cabinet** and check the banner. **SIMULATION - NOT LIVE** identifies example data. The bench inventory is suitable for learning the interface.
2. Search by ID or name. Cycle the type filter if the list is long. Clear the query and broaden the filter if a result disappears.
3. Select an asset. Follow the available branch links to related equipment and inspect the meter details where present.
4. Go back to the previous asset to follow another branch. If a reading is missing, check the inventory association and measurement source.

## What a result proves

A matching label tells you which record the interface found. A branch link describes the supplied topology. A meter value applies to its measurement boundary. Several downstream circuits may share that meter.

The page is read-only. MANUAL refers to navigation. A diagram or zero reading cannot establish electrical isolation. A complete live site inventory remains installation work.

[Cabinet view implementation](../../hmi/firmware/components/application/cabinet/cabinet_overview.c) · [Current scope](../known_limitations.md)

---

← [Water](water.md) · [Diagnostics](diagnostics.md) →
