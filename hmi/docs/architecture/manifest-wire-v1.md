# Manifest body v1 (#53 / #71)

The communication transfer envelope supplies the nonzero manifest revision and
an externally authorized, complete body of at most 2048 bytes. The serialized
configuration owner calls `hmi_manifest_wire_apply` with its local trusted
schemas. The function does not establish identity or grant authorization.

UTF-8, LF-terminated records (no CR, NUL, empty lines or trailing delimiters):

    S;climate.zones;1
    I;new_zone;New zone;floor=Upper floor

Each S record selects a locally known schema/version (positive decimal without\nleading zeros); subsequent I records
belong to that schema until the next S record. Every trusted schema must occur
exactly once, even when empty. An instance record contains its canonical ID,
display label and optional semicolon-separated metadata key/value pairs.
No escaping is defined in v1: semicolon separates fields and equals separates
metadata keys/values; neither may be embedded in metadata values. Metadata
values must be nonempty. Metadata types are resolved by the trusted schema: text as UTF-8, booleans as 0/1,
integers as decimal within their type bounds, finite floating point numbers
as decimal optionally with exponent. IDs, display lengths, required and
duplicate metadata, schema completeness, and the resulting allocation are
validated by the existing collection and configuration managers. Any malformed
or unsupported body is rejected without activation. No remote ledger,
permissions or field definitions are accepted.

The returned manager status distinguishes confirmed activation or unchanged
equivalent revision, rejected input, verified old storage and recovery
required. The transport can emit applied only for confirmed OK/UNCHANGED
after the serialized owner completes. No production subscription or RTU
provisioning is enabled by this decoder.
