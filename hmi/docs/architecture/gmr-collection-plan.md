# Dynamic collection planning — #53 increment B

The portable `gmr_collection_plan` contract converts a full versioned inventory
manifest and trusted schemas into a sorted, bounded list of stable field
identities for the existing address ledger. It is not a running registry
membership manager. Nothing is registered, persisted, commissioned or sent on
the wire by this increment.

## Contract

- A trusted firmware schema specifies immutable dotted schema ID, version,
  field ID/type/unit, actor policy, freshness and numeric range. A manifest
  provides only schema version, stable instance IDs and UTF-8 display labels.
  It cannot grant permissions or modify field types. Schema-owned typed instance metadata (e.g. floor) is validated as part of the staging increment; see gmr-collection-staging.md. No real house inventory is embedded.
- The complete manifest includes every registered schema exactly once, even
  when empty. Canonical field identity is schema ID + instance ID + field ID;
  rename and reorder do not change identity. Instance/field IDs are single
  ASCII canonical segments. Labels are valid UTF-8, not machine keys.
- Bounded planning limits: at most 16 schemas, 32 fields per schema, 512 active
  identities (GMR maximum, not the current default registry capacity). The
  caller provides all input arrays and output storage. No heap allocation,
  I/O, callbacks or live data mutation; management calls are serialized.
  Actual deployment capacity must account for static slots, tombstones and
  available RAM, not merely the planning maximum.
- Validate the entire input before output. Duplicate IDs/fields/schemas,
  unknown schema, wrong version, malformed text, invalid trusted field
  contract and excessive count fail closed. Insufficient buffer returns the
  required count and leaves output untouched. Other errors leave both outputs
  unchanged. Empty full inventory is valid; omission of a schema is not.
- The caller stages a candidate ledger, validates all reserved ranges and
  tombstone capacity, applies the complete identity set at the manifest
  revision, then eventually persists and activates it atomically. This
  function checks only that revision is nonzero; monotonic revisions and
  same-revision full manifest equivalence (including labels) belong to the
  activation/persistence contract. It does not choose address ranges or
  authorize manifest delivery.

## Verification

Host tests cover full-set planning, deterministic names, rename/reorder and
ledger stable placement, removal without removing another collection, malformed
UTF-8, duplicate IDs, wrong version, invalid policy/range, capacity, short
buffer and empty vs incomplete inventories. Test also checks the header in C99.
Production/bench builds are required. No runtime or physical test is claimed.

Next: transactional persistence and directory wire contract with #54, using the staged descriptor and atomic membership APIs. Preserve previous active revision on failure.
