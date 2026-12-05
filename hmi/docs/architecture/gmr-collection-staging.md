# Collection descriptor staging — #53

The new `gmr_collection_stage` operation in gmr_collections.h combines the
existing collection planner and stable address ledger into an isolated candidate.
It builds descriptors accepted by the atomic membership primitive in #66.
It does not activate or persist them itself.

- Caller passes trusted schemas, a full newer manifest and the current ledger.
  The planner validates identities and metadata; the stage clones the ledger
  via its existing versioned codec, applies membership to the private clone
  and preserves tombstones. Active ledger/registry are untouched.
- Descriptor name = schema.instance.field, group and owner = schema ID;
  display name = instance label + " / " + field ID (reject overlength, no
  truncation). Copy type, unit, actor masks, TTL and range from trusted schema.
  External manifest cannot supply these or addresses. Output ordered by handle.
- Optional/required typed instance metadata is defined by trusted schema, at most eight keys. Manifest values must match the declared type (bounded UTF-8 TEXT, finite floats, BOOL 0/1, I32/U32); unknown/duplicate keys and missing required keys fail. Metadata remains configuration, not a live writable GMR signal. Example: a zone has required TEXT floor and optional I32 ordinal. No production zone inventory is embedded.
- Numeric and BOOL fields use native wire width and ledger placement.
  TEXT reserves its stable slot but remains unmapped; no guessed wire format.
  MQTT topic unset: named transport derives canonical name using its configured
  prefix. New optional wire encodings require an explicitly trusted schema
  extension coordinated with #54, not arbitrary manifest metadata.
- Caller owns input and output buffers; candidate output must initially be
  NULL and is caller-owned on success. Short output reports required count.
  All other failures leave outputs and active ledger untouched. Same revision
  rejected conservatively until durable full-manifest equivalence is defined.
  Older revision rejected. Empty full manifest valid.
- Bounded transient allocations are identity array, ledger codec buffer and
  candidate ledger; no allocation inside live GMR lock. Actual target heap,
  stack, timing and maximum configuration size require measurement. Caller
  serializes management and supplies the matching configured range.

The host test links the actual planner, ledger and GMR core; stages, explicitly
activates in a test registry, renames/adds/removes, checks retained samples,
tombstone exhaustion, output rollback, stale revisions and empty manifests.
The active ledger bytes are compared across both successful and failed staging.

## Reservation preflight

`gmr_ledger_get_range` exposes the full interval (including empty/tombstone slots).
`gmr_collection_check_reservation` checks configured static/legacy/other
reserved intervals, actual registry capacity, 16-bit address boundaries and
pairwise conflicts before activation. A dimension can be absent, e.g. a legacy
bank reserves only physical words. The caller must pass the complete deployment
reservation list; no production addresses are assumed. `gmr_validate_dynamic`
runs the same preflight as `gmr_replace_dynamic` on the active registry with
its structural revision, without mutation. It catches conflicts even in unused
parts of the dynamic reservation. This is not a reservation across storage I/O:
the persistence owner still needs a serialized management transaction and
fenced activation. These APIs do not commission any transport.

## Remaining work

Full-manifest equality, restoration of inactive identities,
transactional manifest+ledger persistence and failure-free activation,
management/session fencing, local directory and transport delivery. No
production caller, real ranges, commissioning, I/O or equipment commands added.
A successful stage alone is not proof of durable commit or collision-free activation; the owner must run both reservation and registry preflight and enforce revision fencing. Tests cover typed metadata, reserved interval boundaries, static collisions and nonmutating registry preflight.
