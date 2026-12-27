# Shared climate GMR consumer — #72 / #53

The common climate reader queries copied climate.zones v1 instance metadata
and resolves the canonical temperature descriptor for every active zone.
All temperatures are read in one structural-revision-fenced GMR batch.
No inventory or room IDs are compiled into the consumer. It preserves
stable ID, label and floor metadata from the confirmed manifest, validates
F32 C descriptors, and maps missing/stale/invalid/valid zero explicitly.
A structural conflict or unsupported schema/capacity clears the visible
snapshot rather than mixing revisions or displaying a partial inventory.
The caller owns reusable buffers and must not copy the snapshot by value,
because its view pointers refer only to its own identity storage.

Capacity: 32 zones, consistent with the default 128-slot registry and four
fields per zone. The synthetic bench reservation currently permits eight
ever-allocated four-field zones, including tombstones. Larger production
inventories require reviewed resource and registry configuration changes.

Bench-only publisher enumerates the same active inventory, writes synthetic
temperature/humidity/observed setpoint/valve feedback atomically via
GMR_SIMULATOR, with the same structural fence. No hardcoded instance list
in the publisher, no actuation, no production linkage. Values are synthetic,
not real household measurements. Host test uses actual configuration manager,
GMR and fake durable store, including arbitrary new zone, rename, old identity
removal, missing/stale/invalid/zero, and denied transport writes in bench.

The GUI/composition-root increment (#23) connects the reader and publisher to
both Heating and VRF summaries and their common detail screen. System Manager
passes the boot-confirmed bench configuration to the GUI for its lifetime;
production passes NULL until dynamic configuration is commissioned. On the
LVGL thread, a 1 s timer uses the injected monotonic clock, publishes only in
the bench build, then reads the confirmed revision. The poll state holds copied
revisions and temperatures, not widget or configuration pointers. Unchanged
ticks do not rebuild rows, and rename/add/remove or quality/value changes
refresh both summaries and the detail list. A clock, query or producer failure
clears the snapshot; a later successful poll recovers. Stale, invalid and
missing rows are explicitly marked. Heating scenario controls no longer own
zone inventory; the GMR producer is its sole source. Existing equipment
simulation remains separate. No physical deployment or production commissioning.

Static memory is bounded by one workspace, one snapshot and the poll state;
no second inventory or large timer-stack allocations are introduced. Actual
heap budget/touch/scroll verification remains part of physical acceptance #11.

## Shared floor detail

Heating and VRF keep the whole-building average on their entry buttons.
The detail screen shows one floor at a time in first-seen manifest order.
Use the arrows to cycle between floors when multiple groups are available.
A missing or empty floor shares the unassigned group. The selector remembers
the current floor text across updates and returns to the first group when it
disappears. This metadata is a grouping label, not a persistent geometry ID.

Each floor reports its own valid/total coverage and mean of valid readings,
including zero. Rows use the shared climate color bands and state why a
temperature cannot be used. The preview exercises selection and loss of
inventory with synthetic data. No room coordinates or equipment links are
inferred. The commissioning defaults and Back destination are unchanged.
