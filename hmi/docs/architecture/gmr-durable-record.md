# Durable manifest and address ledger record — #53

This increment provides a portable, owning, validated configuration snapshot.
It does not perform storage I/O or change the live registry. The next increment
will implement the serialized durable commit and runtime activation protocol
using the storage port from #79.

## Record format v1

A single bounded byte stream, maximum 65536 bytes (API ceiling, not a promise of
installed NVS capacity). Multibyte integers and IEEE-754 bit patterns are big
endian. Text is a one-byte byte count followed by exactly those bytes; no NUL
terminator on wire. Existing canonical names and UTF-8 metadata limits apply.

| Offset | Field |
| --- | --- |
| 0 | Magic GMRR (4 bytes) |
| 4 | Format version u16 (1) |
| 6 | Schema entry count u16 |
| 8 | Manifest revision u64 |
| 16 | Embedded GMRL ledger size u32 |
| 20 | Complete existing ledger snapshot (including tombstones and its CRC) |
| Following | Manifest entries, sorted by schema ID |
| End-4 | CRC32/ISO-HDLC over all preceding bytes |

Each entry: schema ID text, schema version u32, instance count u16, instances
sorted by stable ID. Each instance: ID text, display label text, metadata count
u8, metadata sorted by key. Each metadata item: key text, canonical type u8,
value (BOOL u8, I32/U32/F32 four bytes, F64 eight bytes, TEXT length+bytes).
No pointer, native structure padding, credentials, or live telemetry is encoded.
Record bytes are canonical for a given manifest and allocation history;
reordering input does not affect output. Floating point signed zero remains
bit-distinct. CRC is not authentication.

## API and boot reconstruction

- `gmr_record_encode` validates the complete schema/manifest and the ledger's
  exact revision, active identity set, types and label bounds before encoding.
  Size query or insufficient output returns required bytes without modifying
  output. Caller owns the buffers and serializes management.
- `gmr_record_decode` validates both CRCs, record/ledger versions, sizes,
  canonical ordering, schema versions, typed metadata, and exact matching
  membership. No extra bytes or embedded NUL accepted. Allocations are bounded
  by record size, schema/metadata limits and GMR capacity. Returns an owned
  record with immutable borrowed manifest/ledger views until destruction.
- `gmr_collection_restore` reconstructs descriptors from the exact stored
  placement without reallocating identities or changing revision. The same
  trusted schema determines type, unit, rights and TTL. Schema owners must
  bump versions for incompatible contract changes.
- `gmr_record_descriptors` exposes reconstruction from the decoded record.
  Activation still requires configured reserved-region validation and GMR
  structural revision checks. Recreated entities begin MISSING, never
  VALID with a previously persisted measurement. Allocation history remains
  in the decoded ledger; boot-time runtime tombstones and producer fences
  must be enforced by the subsequent management transaction.

Same-revision equality of the complete manifest can now be checked using
canonical record bytes. This API deliberately does not choose a durable
commit, idempotent ACK, or rollback policy. The manager must retain the
previous active revision on failed validation and reconcile uncertain storage
commit results by reading durable state before acknowledgment/activation.
No GMR lock may be held across storage I/O; actual structural exclusion,
failure-free activation, fault injection, recovery, configured capacity and
NVS integration remain next. No remote commissioning or flash.

## Validation

Host test uses real schema planner, ledger and registry; round trip with typed
metadata, removal/tombstone, label rename, metadata reorder, reconstruction,
MISSING after reboot, CRC and CRC-correct structural corruption, wrong schema
version/revision/membership, short buffer and subsequent allocation without
tombstone reuse. Both firmware builds compile the codec. Physical storage
capacity, power interruption and latency require separate validation.
