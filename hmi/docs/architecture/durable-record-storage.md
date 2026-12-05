# Durable record storage reconciliation — #53 / #73

The configuration layer exposes hmi_record_store_reconcile, a portable
single-record storage policy over I-STORAGE. It does not own GMR, encode
a manifest or configure any production namespace/key.

The caller supplies the exact validated canonical old and candidate bytes,
exclusive ownership of the record during I/O, and bounded non-overlapping
scratch storage. Explicit known absence is represented by {NULL,0}; an
unavailable or corrupt old record must never be treated as absence.

1. Read the stored record. Exact candidate bytes mean idempotent success
   without another write. Exact expected old bytes (or known absence) permit
   a commit attempt. Any other contents/read error require recovery; do not
   overwrite unknown state.
2. Attempt the complete candidate commit. Always read the record again,
   even when the storage provider reports success or COMMIT_UNKNOWN.
3. Return NEW only when the exact candidate bytes are observed; OLD when
   exact old bytes or known absence are observed; otherwise return
   RECOVERY_REQUIRED. The report includes raw storage outcomes and whether
   commit/readback were attempted. No automatic retry, erase or fallback.

The future configuration manager reserves the GMR structural transaction
before this call, activates only on verified NEW, aborts on verified OLD
and blocks provisioning when durable state is uncertain. This helper is
not the transaction manager; it does not itself reserve, activate, invalidate
producers or implement boot recovery. The caller must enforce schema,
revision and ledger history validation and reconcile any recovery-required
state before another attempt. The provider's readback is not proof of
physical power-fail durability; verify NVS capacity and power loss on hardware.

Host fault injection covers uncertain commit that retains old or stores new,
nominal success with old/unavailable readback, mismatched contents, missing
record, idempotent retry, size limits and refusal to overwrite unknown state.
The actual NVS consumer and boot wiring remain separate.
