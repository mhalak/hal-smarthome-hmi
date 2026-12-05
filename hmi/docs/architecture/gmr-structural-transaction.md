# Structural transaction reservation — #53

This increment separates registry structural changes from ordinary sample I/O.
A trusted, serialized management owner can prepare a complete dynamic
membership candidate before committing a durable configuration record.

1. `gmr_prepare_dynamic` allocates and copies the candidate outside the data
   mutex, validates the copy against the current structural revision and
   reservation under the mutex, and returns a nonzero registry-local token.
   No live member, sample or revision changes. Allocation/validation failure
   leaves outputs and registry unchanged.
2. While the token is outstanding, ordinary registration and dynamic
   replacement return GMR_CONFLICT. Reads, writes, snapshots, directory queries
   and expiry continue using the current active membership. No mutex is held
   across the external storage operation.
3. `gmr_commit_dynamic` uses the owned, already validated copy under the
   mutex. No allocation, I/O or further failure-prone validation is needed.
   Retained entities keep the latest concurrent samples; removed entities
   become inaccessible; new/reactivated entities start MISSING. Every
   successful commit advances the structural revision exactly once, including
   a manifest-only metadata change. Existing fenced producer operations with
   an older structural revision fail. Memory is freed outside the mutex.
4. `gmr_abort_dynamic` releases the candidate and token without changing the
   active structure or its revision. Wrong/stale tokens fail without mutation.
   Tokens are not credentials; only the trusted management owner may use them.
   The owner must complete or abort before destroying the registry.

The original immediate gmr_replace_dynamic operation remains available
and idempotent on identical descriptors, unless a reservation is active.
No change to the sample-generation counter is caused by a structural commit.
Consumers must observe the structural revision and refresh membership.

Transient memory: at most one owned descriptor array per prepared transaction,
bounded by its configured dynamic slot count. Concurrent preparation is not
an intended management workflow. Actual heap budget and latency must be
measured on the board. No storage I/O or callbacks inside the GMR lock.

## Verification and remaining work

Host test exercises stale revision, owned candidate copies, token exclusion,
normal producer writes during reservation, commit/abort, metadata-only
structural fence, removed/reactivated entities and stale fenced writes.
Existing membership and directory concurrency tests remain regression gates.

This is the structural prerequisite for durable activation, not an NVS
configuration manager. Next: restore inactive ledger identities at boot,
validate full durable history, reconcile uncertain commit outcomes with
canonical record readback, implement boot recovery and storage fault tests,
and fence producers across manifest/session boundaries. A local structural
token does not authenticate remote requests or prevent stale requests that
were not associated with the previous revision. No production config, flash
or equipment control.
