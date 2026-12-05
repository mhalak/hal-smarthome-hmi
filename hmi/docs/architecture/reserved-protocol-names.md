# Reserved protocol name segments — #53 / #71

Canonical registry names, ledger identities, schema/field IDs and instance
metadata IDs cannot start a dot-separated segment with an underscore.
Internal underscores remain valid (e.g. sample_a, pv_power). This reserves
the protocol control namespace for explicit directory and future management
operations such as _dir. Reject at registration, manifest planning and ledger
decode; no silent normalization or reuse of an old identity.

A previously persisted record using a now-reserved name must fail closed
and require an explicit migration. No production inventory has been
commissioned by this change. This grammar alone is not authentication or
authorization; privileged provisioning remains disabled by default.
