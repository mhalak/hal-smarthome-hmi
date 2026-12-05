# Atomic GMR dynamic membership — #53 runtime increment

## Provided management port

`gmr_replace_dynamic(registry, range, expected_revision, descriptors, count,
out_revision)` is a trusted internal operation in `gmr_management.h`. It
replaces a complete desired dynamic descriptor set in the existing registry.
A caller supplies explicit stable handle assignments from the address ledger,
not auto-allocated handles. This is not a remotely callable manifest API.

A single immutable dynamic reservation covers the specified handle interval
and the entire corresponding physical word interval, including unused slots,
stride padding and inactive identities. Static registration cannot enter
either interval or reuse any dynamic name/topic. Reservation creation rejects
existing static collisions; auto-allocation skips the reserved handles. Mapped
descriptors must start at their own stride base and fit its width; unmapped
descriptors are allowed. The caller must use the ledger's matching reservation.
No production range is chosen. Text wire mapping is still not supported.

## Atomicity and lifetime

- Structural compare-and-swap uses the current GMR revision, not the manifest
  or ledger revision. All validation happens under the same mutex used by
  reads and writes. The commit mutates in place, does not allocate or call
  storage/callbacks, and cannot partially fail after validation.
- Existing static entries are untouched. Dynamic slot identity, type, unit,
  group, owner, permissions, freshness, range and mapping remain immutable.
  Only display name may change; a rename preserves the latest sample.
- Removal clears the sample and makes the handle inaccessible to normal
  readers/writers, retaining the descriptor as a boot-local tombstone.
  Reactivation of the same identity starts MISSING. A different identity
  cannot reuse the handle, name or topic. Future boot restoration depends on
  the persistent ledger and matching manifest, not on these volatile tombstones.
- Revision advances once on structural change (including initial reservation);
  identical replay does not advance it. Sample generation is unchanged by
  membership operations. Observers must watch revision independently, refresh
  their handle set, and not interpret change-since as a membership event stream.
- Callers own stable input arrays and serialize management. Ordinary readers
  and producers may run concurrently; not ISR-safe. Bounded scans are quadratic
  in configured capacity/candidate size. No new heap allocation, but per-entry
  state and mutex hold time must be measured on target before commissioning.

## Deliberate limitations

This primitive does not construct descriptors from schemas, restore tombstones
from storage, commit manifest+ledger durably, guarantee activation after
durable commit, or fence old-session producer events on reactivation. Those
are later management/transport contracts. No active caller is added to firmware;
existing static behavior remains unchanged when no reservation is configured.
No remote provisioning or equipment commands are enabled. Schema changes other
than display rename require a separately agreed migration. Runtime revision CAS
does not by itself solve persistence or transport authorization.

## Verification

Host test test_gmr_membership.py covers reservation collisions, wrong stride,
CAS conflict, all-or-nothing rejection, duplicate descriptors, rename and
reorder, sample preservation under concurrent producer/reader, removal,
reactivation, tombstone identity protection and static auto-allocation outside
reserved slots. C99 declaration compilation and both firmware variants are
required. Physical validation and timing/heap measurements remain separate.
