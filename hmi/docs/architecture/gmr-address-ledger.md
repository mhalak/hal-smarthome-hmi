# GMR stable address ledger — first #53 increment

The ledger is a bounded, portable allocator and persistence codec, not yet a running
collection manager. A single management task owns it. The GMR core in #52 owns
current values; this ledger owns the reservation history for dynamic fields.

## Identity and allocation

A manifest lists the complete desired active set of stable canonical field names
and types, e.g. `climate.zones.kitchen.temperature`. The instance ID is an opaque,
immutable machine key; a user-visible rename changes the display label, not this
key. A type change requires an explicit migration. No actual room IDs or
production address ranges are chosen by this increment.

A configuration reserves a disjoint interval of logical handles and physical
Modbus words. Slot i (zero-based) gets:

- handle = first_handle + i
- name index = 2 * handle - 1; value index = 2 * handle
- physical value base = base_address + i * stride_words

Each previously unseen identity gets the next never-used slot, allocated in
canonical lexical order for each full manifest, independent of input order.
Old identities retain their exact slot; deletion produces a tombstone; only the
same identity/type can reactivate it. Capacity includes tombstones. Exhaustion
rejects the whole manifest, not an implicit reassignment. The authoritative
persisted history, not just the current set of names, determines addresses.
Independent ledgers with different history can have different assignments.

A full manifest revision must be nonzero and monotonic; identical revision is
idempotent only for identical membership/types. Preflight checks all entries,
duplicates, type conflicts and remaining capacity before changing anything.
The algorithm uses bounded quadratic scans with no temporary allocation. The
caller must supply stable input buffers and serialize calls.

## Proposed physical value layout (requires #54 agreement)

Fixed stride of at least 33 words permits all currently supported scalar types
without shifting any later address. BOOL=1 word, I32/U32/F32=2, F64=4,
TEXT=33 (proposed: UTF-8 byte length word plus 32 words of bytes, high byte first,
zero padding, at most 63 bytes). Numeric values are proposed big-endian
word order, IEEE-754 for floats. This is placement metadata only: #52 still
rejects physical TEXT mapping until wire semantics are agreed and implemented.
No wire reads/writes or name directory are implemented by this ledger.

Reserve the separate metadata/directory range in #53/#54. It must expose logical
odd name/even value pairs, stable handle, physical value range, type, unit,
quality, access, revision, UTF-8 length and bytes, and bounded enumeration.
The physical Modbus address is not the odd/even logical index. Define coherent
directory snapshots, pagination, atomic manifest upload/commit and equivalent
MQTT discovery before wiring. Never guess deployed base ranges or overwrite a
static GMR mapping. Validate all reserved ranges across collections at the
management layer; this isolated ledger validates only its own interval.

## Persisted reservation snapshot v1

Canonical byte stream; unsigned multibyte integers big-endian:

| Offset | Field |
| --- | --- |
| 0 | Magic GMRL (4 bytes) |
| 4 | Format version (u16, 1) |
| 6 | First handle (u16) |
| 8 | Slot capacity (u16) |
| 10 | Physical base address (u16) |
| 12 | Stride in words (u16) |
| 14 | Ever-used slot count (u16) |
| 16 | Manifest revision (u64) |
| 24 | Records in slot order: type byte, active byte, name byte length, ASCII name bytes |
| End-4 | CRC32/ISO-HDLC over all preceding bytes (u32) |

Restore rejects truncated/oversized data, CRC mismatch, invalid config/version,
invalid type/active flag/name, embedded NUL, duplicate identity and extra bytes.
Only successful decode returns a new ledger. CRC detects accidental corruption,
not malicious modification or authentication. No telemetry values are saved.

The caller must validate the matching schema/manifest, authorization and all
address ranges; stage the candidate ledger, persist it and the matching
manifest in one atomic versioned commit, then activate the GMR snapshot. A
failed persist must leave the previous authoritative revision active. Actual
NVS integration, schema registration/instance provisioning, UTF-8 display
metadata validation, atomic GMR membership replacement, directory encoding and
gateway delivery are follow-up #53/#54 increments. This PR does not implement
those guarantees end to end.

## Verification

Host tests cover sorted allocation, logical pair arithmetic, add/remove/re-add,
capacity including tombstones, wrong/duplicate types and stale revisions,
snapshot round trip, corrupt/truncated storage, address boundaries. Both
firmware variants compile the new component. No production config or flash.
