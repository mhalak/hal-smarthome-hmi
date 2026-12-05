# Read-only GMR Explorer — #55

Diagnostics now includes a bounded live GMR Explorer, while preserving the
touch-test counter. It is an LVGL-thread-only consumer of the same
gmr_directory_page API as the transports. No writes, actuation, credentials
or communication service references are added.

- Search canonical/display name/group, using existing ASCII-insensitive
  GMR matching. Exact-first shows exact matches when available; the Contains
  button explicitly expands to all substring matches. Use #1..#512 for an
  exact stable handle lookup; inaccessible or unused handles return no row.
- Four rows per page, Prev/Next, bounded cursor history. All records and
  metadata are copied; no pointers into live registry entries. Structural
  revision changes reset pagination/selection; a changed sample generation
  refreshes values without rebuilding controls. Revision conflicts retry
  once, then show unavailable. Actor LOCAL read policy applies throughout.
- The selected row shows canonical/display name, group, owner, typed value
  and unit, quality, monotonic age, handle, logical odd/even indices,
  physical Modbus span and encoding, assigned descriptor MQTT topic, access
  masks, individual TTL and source-UTC availability. Non-valid readings
  display --, not zero. No source connection state is inferred from a valid
  measurement; actual transport diagnostics are a separate #73 increment.
- Search keyboard is hidden on selection, navigation, settings or AUTO
  timeout. The common dashboard lifecycle refreshes only the active view,
  every second with the injected monotonic clock. No allocation of row
  widgets on refresh; fixed model storage, no enumeration of hidden entries.
- Host tests exercise exact and substring queries, ID access filtering,
  sparse pages, structural resets, valid zero, expiry and unavailable
  registry. Both firmware builds must pass; actual 800x480 layout, keyboard,
  touch and scrolling remain physical acceptance items. Dynamic inventory
  becomes visible through the existing registry when boot activation is
  wired; no invented production addresses or data. No deployment.
