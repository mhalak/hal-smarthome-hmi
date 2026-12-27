# Electrical Cabinet — read-only bench acceptance

Cabinet displays a read-only inventory. The [Cabinet JSON v1 field reference](../architecture/cabinet-json-v1.md)
and [synthetic example](../../../shared/fixtures/cabinet/v1/example.json) define the input.
Bench builds use synthetic wiring and readings. Standard live and hardware-test
images ship without site records. The physical panel can hold private records
in the Cabinet data partition. There are no switching commands on this screen.

## One-file update

The initial upgrade requires both the compatible application and its new
partition table. Preserve a verified rollback image and existing table first.
The new data partition starts after history and does not move existing
partitions. Before commissioning it, verify the reserved range is unused.
Do not install an application-only upgrade and assume the table has changed.
The updater refuses a missing or overlapping partition and never writes a
partition table, bootloader, application, credentials or history.

Use Python 3.10+ and the ESP-IDF 5.5.6 Python environment with esptool 4.x.
Install the HMI Python requirements once. From the repository root run

```sh
python -m pip install -r requirements-hmi.txt
python hmi/scripts/cabinet_update.py /private/cabinet_en.json
python hmi/scripts/cabinet_update.py /private/cabinet_en.json --upload
```

The first Cabinet command validates and packs in memory without touching
hardware. The second uses native ESP32-S3 USB Serial/JTAG and restarts the
display. Omit the file argument to use the file picker. With multiple boards,
specify the desired port using `--port COM4` or the appropriate device name.
Use `--previous /private/old.json` without `--upload` for an offline comparison.
On first transfer from a compiled catalog, the same option supplies a reference
if both slots are erased. Later uploads always compare against the active slot.
Review older export dates, dropped warnings or IDs, moved IDs and reassigned
addresses against the source. Type `UPDATE` only if all changes are intentional.
Cancelling leaves both slots intact. A successful verify confirms the write.
After restart check the inventory date, counts, warnings, search,
graph and popup. A failure during transfer leaves the prior active slot intact.

### Device format and recovery

The host validates JSON, generates search aliases and maps icons once. It
packs a data-only index into one of two 256 KiB slots in partition `cabinet`
(data subtype 0x40 at 0x460000, length 0x80000). The panel maps the slots
read-only at boot. It uses the newest complete decodable generation, then
the other slot, then the optional compiled inventory. Without a usable source,
the inventory is unavailable. Re-upload a prior JSON to revert intentionally.
Copies and device backups contain private inventory data. Keep them out of Git.

The private transport format is CBI1. A little-endian prefix contains
four magic bytes, a nonzero 32-bit generation, 32-bit payload length and
16-bit record and room counts. A 32-bit CRC32 of the prefix and payload
follows. The payload contains the revision, room labels, then records. Each
record holds 16 flag bits, one byte each for icon, metering, UPS and link count,
then the fields in `cabinet_update.py` order and its linked IDs. Strings are
NUL-terminated UTF-8. Missing fields are empty. CRC detects incomplete writes.
It does not authenticate a source. Use only a trusted physical USB connection.

## Optional compiled fallback

Use a private directory outside the checkout for the source files, generated
index, build directory and sdkconfig. Use Python 3.10 or later and the project's
ESP-IDF environment. The following example runs from the repository root with
a pre-existing private directory.

```sh
python hmi/scripts/cabinet_export.py /private/cabinet.json /private/cabinet_site.inc --header /private/cabinet_confirmed.h
idf.py -C hmi/firmware -B /private/build -D "SDKCONFIG=/private/sdkconfig" -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.live.defaults" -D "HMI_CABINET_FILE=/private/cabinet_site.inc" build
```

The header argument is optional. The importer accepts confirmed-only, read-only Cabinet v1 JSON. When supplied,
the companion header is parsed as text to cross-check the revision, relay
addresses and documented paths, including meters. The importer keeps input
assignments, warnings, source rows and address-only records separate from
confirmed connections. Correct validation errors before building. Only use
the generated index as the CMake input.

Only changing the compiled fallback requires repeating the import and build.
For routine updates use the one-file workflow above. CMake caches the path.
Use a separate clean build directory without `HMI_CABINET_FILE` for a public
build. A static export contains no live meter values.

## Acceptance on the 800 × 480 display

- Check the page in AUTO and MANUAL. Verify navigation, Settings and inactivity while the keyboard or a popup is open.
- In the synthetic **BENCH v1** case, look up R150, X150 and coffee. Check exact matches before partial matches. Try type filtering and vertical scrolling. **Expand** shows up to eight items. Selecting an item restores the graph with five results below it. An empty search offers a reset.
- Select R150 and use **Next path** to see both loads. Tap M 1 to verify the shared branch scope, meter readings and relay feedback. Close with the cross or outside the popup. Check that the selected row and search survive dismissal.
- X 2 has explicitly absent relay and meter. X 3 has unknown RCD and relay, three-phase supply and an unverified CT association. M 2 shows valid zero W and A. A CT annotation identifies a monitored asset without implying series wiring.
- Tap **Next case** for a disconnected gateway, stale cabinet temperature, stale relay feedback and stale active power. Check missing voltage and current alongside valid cumulative energy. Advance again to check the unavailable inventory.
- Advance to the 60-relay simulation. Scroll the list a single row in each direction and then several rows. Verify that only a tap changes the selected output. Dragging on the diagram must leave the relay unchanged. Tap the board for its address.
- Tap a known phase, RCD or breaker after searching for one relay. Confirm the search clears and all outputs on that branch appear. Verify the group hides the prior relay, address and load. Choose a row and check the counts against the entire export. Repeat through **All branches** and then apply room and type filters. Hold a component to open its shared popup.
- Check a relay with missing phase, RCD and breaker IDs. Each missing ID gets a grey question mark and dashed links. Tap each to check the missing-data popup. Unknown IDs must never group unrelated records. A shared output voltage must never select a branch. Explicitly inapplicable protection and signal-only rows omit those stages.
- With a local export, check revision, input and circuit counts, room and warning filters, searches without accents, linked relays, source rows, full warning text and missing readings. Check clipping, touch response and memory during repeated searches and popup changes.
- Record candidate SHA, artifact digest and physical results separately.

## Ownership and remaining integration

The LVGL thread can also receive a validated inventory and telemetry through
`cabinet_overview_render`. The caller retains the immutable arrays until the
next replacement. Live network synchronization and telemetry mapping for
exported records remain separate integration work. Other display
sizes and physical performance require hardware checks.
