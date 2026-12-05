# Energy registry consumer — #51

The live Energy view no longer stores a private latest snapshot. Its current
PV, grid and house readings are resolved by canonical names and read in a
single revision-fenced GMR batch. Descriptors must be F64 watts. Missing or
unreadable/incompatible descriptors remain unavailable; a structure change
during resolution yields a missing frame and is retried at the next refresh.
No physical addresses, topics or transport API in the dashboard.

The composition root supplies the BSP monotonic clock (same 64-bit time base
as the adapter) and registers the three production descriptors using the
existing shared communication bootstrap even when communication is disabled.
Transport startup is refused on bootstrap failure. The temporary bootstrap
owner remains communication; extraction to a neutral registration service is
a subsequent architecture cleanup. No production transport settings assigned.

GMR quality is authoritative. Valid samples additionally use the existing
Energy plausibility/format evaluator, signed grid convention and 30-second
freshness ceiling on monotonic receive age. Unknown source UTC is not
fabricated; legacy transports supply receive time, not source time. UTC
source validation and skew-based derived house calculation remain disabled
until the corresponding clock/source contract is verified. Valid zero stays
zero; invalid/stale/missing never become plausible numeric values. The pure
v1 contract evaluator and its fixtures remain unchanged.

Bench builds link the simulator publisher only and do not start real
communication, even if stale NVS settings request it. Their own runtime
global registry is initialized with simulator-only write access for the
three canonical power entities, not transport write access. Every scenario
writes the three power readings atomically and reads them using the same
consumer as production. The existing synthetic history and consumer arrays
remain labeled simulation-only visual fixtures, not a GMR history service.
Production does not link the bench publisher and rejects simulated renders.
The simulator currently initializes an empty registry at UI startup; the
composition root must move this bootstrap before dynamic activation when
the synthetic collection is integrated.

The host test links the actual registry, portable C consumer and bench
publisher: positive/negative/zero, 64-bit time, per-reading missing/invalid/
stale, invalid units and plausibility, no derived values, simulation parity
and transport write denial. Existing contract tests remain regression gates.
No live HA readings, dynamic consumer inventory or physical validation
claimed. Actual UI timing, transport commissioning and final end-to-end
parity require follow-up.
