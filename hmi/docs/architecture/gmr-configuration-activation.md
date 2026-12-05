# Configuration activation manager — #53 / #68 B2

A trusted single-owner synchronous service in the configuration layer composes
the GMR record codec, stable ledger, structural transaction and I-STORAGE
readback policy. The manager owns its dynamic range exclusively; no other
membership API or storage writer may modify it. Construction receives trusted
schema definitions, complete configured reservations, a registry, storage
provider/key and record byte budget. All must outlive the manager. No real
deployment ranges or default NVS key are assigned.

## Lifecycle

- Create validates the trusted schema and configured range/budget.
- Boot before producers start: known absent record reserves the empty range.
  Otherwise decode and validate the complete record against the schema and
  configured range; reconstruct active descriptors and all inactive identities;
  prepare and commit one structural transaction. No storage writes on boot.
  Every live value starts MISSING. Bad record, unavailable storage, incompatible
  range or identity collision latches recovery; never erase/factory-reset.
- Apply accepts a full newer manifest. Stage a new ledger from the authoritative
  old ledger (never trust an externally provided address history). Encode
  canonical bytes and decode an owned candidate. Validate full history and
  reserve structural revision before storage. Prepare copies all descriptors;
  samples continue updating during I/O.
- Preflight/commit/readback via hmi_record_store_reconcile. Verified NEW:
  commit the already prepared runtime transaction and adopt the candidate.
  Verified OLD: abort, retain old manifest/membership and permit a later retry.
  Unknown durable contents: abort activation, keep old live membership and
  latch RECOVERY_REQUIRED. No further provisioning or success acknowledgment
  until controlled cold boot with a fresh registry and verified record.
- Same revision requires canonical byte equality (including metadata) and
  verified durable contents; no repeated write or structural revision change.
  Older revisions, incompatible or oversized manifests are rejected.

gmr_prepare_dynamic_history takes active descriptors followed by inactive
descriptors, validates all identities together and requires previously known
identities to remain in history. Tombstone descriptors are reconstructed from
the trusted schema and persisted identity/type/placement with a placeholder
display label. They reserve names/slots, not samples; they are never included
in the readable directory. Static aliases to removed identities are refused
even after reboot. Re-activation uses the original slot, starts MISSING, and
requires a new producer sample. Incompatible historical schemas require a
controlled migration, not silent address reuse.

All staging allocations occur before durable commit. Commit changes the
registry revision even for metadata-only changes; unchanged live samples
retain the latest concurrent updates. The management owner must serialize
calls and provide immutable schema/manifest inputs. The borrowed active
manifest is for this owner only; future public collection query must copy
metadata under a lifecycle/revision fence. This service does not yet start
from the actual firmware composition root. Configure production ranges,
capacity, NVS partition and authorized provisioning separately. Producer
session fencing must be enforced by the transport for requests originating
before reactivation; the structural fence alone is not authentication.

## Verification

Host integration test links the actual registry, ledger, schema planner,
record codec, configuration manager and storage policy with injected storage.
Covers absent boot, idempotency/reorder, same-revision conflict, verified old
after uncertain commit, verified new after uncertain commit, producer writes
during storage and structural exclusion, tombstone/static conflicts at boot,
restored missing data, uncertain readback with recovery latch, subsequent
cold boot, stable new/re-added slots, wrong configured range and corrupt
record. Both firmware variants compile the new service. No actual NVS
power interruption, memory/stack budget or hardware test claimed.
