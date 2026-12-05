# Read-only GMR directory page — #53 / #55 / #71

The registry read port now offers gmr_directory_page in gmr_registry.h.
One operation copies a bounded page of descriptors and effective samples
under the registry mutex, along with structural revision and value generation.
This prevents a descriptor from one configuration being combined with a
sample from a different configuration. No heap allocation, callbacks or
storage I/O occurs inside the operation.

- Caller-owned output, one to eight rows. Use a reusable buffer (not a large
  GUI or transport task stack frame). Scan at most GMR_MAX_CAPACITY entries.
- Search canonical/display names and groups with the existing ASCII
  case-insensitive exact, prefix or substring grammar. Empty substring
  enumerates all readable entries. Sort by stable handle, not display label.
- Each row carries the descriptor, effective typed sample, logical name index
  2h-1 and value index 2h. Physical value span and wire type are independent
  descriptor metadata. Missing has no known age; otherwise monotonic age
  saturates at zero if caller captured time before a concurrent write.
  Non-valid values cannot be treated as numeric zero.
- Actor read permission is checked before including a match, and inactive
  tombstones are excluded. Total match count is filtered by the same policy.
- First page uses after=0 and may omit expected_revision. Continue using
  next_after and the returned structural revision with unchanged actor/query/
  mode. On structural change restart enumeration; CONFLICT does not modify
  outputs. A page is a coherent sample snapshot, but different pages may
  have different value generations. Do not promise simultaneous values across
  all pages. No lifetime-sensitive pointers to entries are returned.

Tests cover exact/prefix/substring filtering, sparse handles, logical pairs,
valid zero, missing, stale, age, access, capacity, structural conflict,
inactive membership and concurrent atomic sample writes. The C header is
compiled as C99. This is a local query model only, not a wire serializer,
full collection instance metadata query, UI Explorer or manifest activation.
The shared directory wire protocol and revision/quality address range remain
to be coordinated with #71. No production topics, physical register assignments
or equipment controls are introduced.
