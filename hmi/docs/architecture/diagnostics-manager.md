# Bounded central diagnostics — #73

Diagnostics is a portable platform service, with a fixed maximum of 16
active errors keyed by source/code. Reports retain first/last monotonic
timestamp, current severity and saturating occurrence count. Clear removes
the active error; capacity overflow is explicit and increments a saturating
dropped-report counter, never silently evicts another error. Status and active
errors are copied under a mutex, no I/O/callbacks under that lock. The
firmware singleton is static and never destroyed.

System Manager publishes startup and component status (registry, configuration,
graphics, communication), firmware app version, uptime, current/minimum free
heap, selected transport, source state and selected communication counters.
Polling occurs in a dedicated low-priority task, not the LVGL thread. The two
existing communication snapshots are separately serialized, not an atomic
cross-counter/source snapshot. Source loss and directory overlap report on
transitions and clear on recovery. Expected disabled transport is not an
error, and uncommissioned dynamic production configuration is explicitly
disabled. Clock failure leaves uptime unknown. Initial startup failures are
recorded before the existing fatal graphics policy where possible; vendor
internal fatal paths cannot be intercepted. No credentials or topic values
are copied. No history or equipment controls.

Host tests exercise bounded errors, repeated reports, timestamps, clear,
overflow, invalid status, stale uptime, and concurrent atomic snapshots.
Both firmware builds must verify the composition wiring. The Diagnostics page provides System health and GMR Explorer modes. The GUI reads a copied diagnostics snapshot once per refresh (at most once per second during regular updates), without taking a transport lock. System health shows component states, version, uptime, heap, selected transport/source, counters and the full bounded active error list. Explorer labels the transport source as system-wide; individual entity quality remains authoritative. The portable formatting test covers unknown metrics and a full error list. Actual heap/stack and polling timing need bench validation.
