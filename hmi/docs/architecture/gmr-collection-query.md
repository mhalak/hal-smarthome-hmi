# Copied collection query — #53 / #72

The configuration manager exposes hmi_gmr_config_query, a bounded copied
metadata query for application consumers. Up to four instance rows per call
contain stable ID, display label and all typed instance metadata; no pointer
into manager-owned storage escapes. A successful empty boot exposes known
schemas with zero rows and manifest revision 0. No query succeeds before
successful boot. Rows are in canonical instance ID order.

Publication uses a dedicated mutex only around confirmed structural activation
and exchange of owned manifest/record pointers. Replaced records are destroyed
after unlock. No storage I/O or staging is under this mutex. Readers can
continue copying the last confirmed configuration during apply, including
an unsuccessful or uncertain write. Recovery health is separate from the
last confirmed inventory; a copied page is not a storage-health indication.

Each page returns manifest revision, GMR structural revision, schema version,
count and next offset. Pagination must keep the same schema and fence against
both revisions. On conflict, discard the enumeration and retry from zero.
Applications resolve canonical field names and read sample values using
gmr_read_batch_fenced with that structural revision. No guarantee of common
sample generation across multiple batches; do not combine values with
metadata from a different structural revision. Management retains exclusive
ownership of its dynamic range. Query callers hold the manager alive, use
nonoverlapping caller buffers, and do not call the borrowed owner-only
manifest/revision accessors from other tasks.

Host test uses real GMR, record codec, activation manager and injected storage.
Covers pre-boot refusal, known empty, canonical ordering, typed metadata copy,
pagination, same-revision read during storage, verified old rollback, rename
and metadata update, stale page conflict with unchanged output, and a
revision-fenced GMR sample read. No physical deployment, remote command
or production address reservation. Common Heating/VRF reader and simulator
publisher are subsequent application integration.
