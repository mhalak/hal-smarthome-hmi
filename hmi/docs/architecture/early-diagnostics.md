# Early Logger and Diagnostics Manager (#56)

## Startup and ownership

```mermaid
flowchart TD
    A[Application entry] --> L[Logger]
    L --> D[Diagnostics Manager]
    D --> S[System Manager]
    S --> B[BSP and remaining services]
```

This is application startup only, not ROM or bootloader instrumentation.
Logger owns text output; Diagnostics owns checkpoint and DTC state. Reporting
components may use their narrow public interfaces; neither service depends
on normal BSP initialization, GMR, graphics, communication or configuration.
Diagnostics may use Logger, never the reverse. Storage will be attached only
after early initialization, through an injected persistence interface.

### I-LOGGER (implemented in this increment)

`logger_init` installs a borrowed context, clock and sink into caller-owned
storage, once before task publication. `logger_write` validates level and
nonzero component group, filters below the configured threshold and copies
at most 159 text bytes plus NUL with a truncation flag. A missing/failed clock
is explicitly unknown; zero with a valid clock is a real timestamp.
Input is literal text (not a format string). Sink failures are distinguishable
from invalid input and filtering. The sink and clock must be thread-safe when
shared. There is no allocation, mutex, or queue in the portable core.

The ESP-IDF adapter is initialized at application entry and uses the existing
ESP-IDF logging console and its configured timestamp/level/routing policies.
Its result indicates submission, not delivery or UART connectivity.
Existing ESP_LOG call sites are unchanged. The synchronous sink can block
in the underlying console; this API is restricted to normal task context,
not ISR, panic or cache-disabled contexts. Physical console routing and
behavior with a disconnected monitor remain target checks. Diagnostics
state recording must not depend on successful console output.

### I-DIAG (target contract; incremental)

The existing bounded active error and status API is preserved. The current
singleton is now initialized immediately after Logger. Future additions:
checkpoint(ID), report_dtc(ID, bounded context), clear_dtc(ID), and copied
read-only snapshots of active DTCs, history and checkpoints. A checkpoint
marks progress, not a fault. Clearing a DTC changes active state, not history.
Repeated reports retain first/last occurrence and saturating counts. Unknown
time differs from time zero; events carry boot identity. State uses bounded
RAM; retain the most recent startup checkpoint across supported reset types
with integrity/version checks. Cold boot and unsupported resets must be
distinguished from a valid retained record. Late persistent storage failure
must leave early diagnostics available. Do not write every checkpoint to flash.

## Stable identifier allocation (approved groups)

24-bit identifier, high byte group, low 16 bits local identifier.
Zero is not a valid identifier. Assign each ID to exactly one checkpoint or
DTC; never recycle it, even after retirement. The existing legacy source/code
pairs are not reinterpreted as new IDs.

| Group | Owner |
| --- | --- |
| 01 | System Manager |
| 02 | BSP |
| 03 | Graphics |
| 04 | GMR |
| 05 | Communication |
| 06 | Configuration |
| 07 | Storage |
| 08 | Application |
| 09 | Diagnostics |
| 0A | Logger |

The next increment will introduce the machine-readable identifier catalog,
explicit compatibility mapping, validator and tests before migrating any
checkpoints or DTC producers. Each catalog entry specifies immutable ID,
kind, owner, description, bounded context schema and DTC severity where
appropriate. No installation-specific or sensitive context.

## Verification boundary

Portable logger tests exercise record validation, filtering, timestamp
validity, text boundaries, literal format characters and sink failure.
Host coverage is not target console or reset-retention coverage. The
remaining checkpoint, DTC, persistent storage and GUI functionality is
tracked in #56; this increment does not diagnose any specific hardware fault.
