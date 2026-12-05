# Storage and time ports — #74 first increment

The BSP exposes portable C contracts with injected providers, plus ESP-IDF
adapters. Existing settings/communication call sites are unchanged until their
owners migrate them. This is not a storage transaction manager or time-sync
service, and no new provider is called by default.

## I-STORAGE

Header: `bsp/storage/hmi_storage_port.h`. A bounded complete nonempty blob is
read or committed by namespace and key. Inputs use 1..15 ASCII alnum/_ names,
up to 65536 record bytes (API ceiling, not installed NVS capacity). The
provider owns implementation; caller owns buffers and serializes access to a
record. No ISR, erasure, formatting, credential access, or multi-record atomicity.

`hmi_storage_read`: return OK and bytes/count, NOT_FOUND, BUFFER_TOO_SMALL
(required size), BAD_RECORD (including malformed provider size), BAD_ARGUMENT
or UNAVAILABLE. Size-query uses NULL and zero capacity. Output bytes are usable
only on OK; failure leaves the caller's count unchanged except a valid size
response. Concurrent writers to the same key are outside this contract.

`hmi_storage_commit`: writes one complete record; a failure after a write
attempt is COMMIT_UNKNOWN, not rollback success. An application must re-read
and reconcile the durable state with its version/integrity policy before
activating or acknowledging a manifest. This is why the #53 persistence owner
must not equate any failed NVS commit with "old record definitely survived".
The ESP provider opens NVS read-only/read-write as appropriate, uses
get_blob/set_blob/commit/close, never erases or reformats, and maps errors
explicitly. Existing settings remain in their current typed record.

## I-TIME

Header: `bsp/time/hmi_time_port.h`. A provider returns a uint64 monotonic
millisecond value and optionally int64 UTC milliseconds. A caller must supply
explicit UTC trust from the clock-sync owner. A plausible calendar date alone
does not establish synchronization. UTC failure or unknown trust yields an
otherwise valid monotonic sample with unknown UTC and zero UTC storage.
Monotonic failure leaves output unchanged. The ESP provider reads
esp_timer_get_time and gettimeofday; it never sets the clock. A local wall
clock is not the remote source's sample timestamp.

## Validation and remaining work

`test_platform_ports.py` exercises fake providers, valid reads/commits, missing,
short buffer, type/record faults, unknown commit, argument bounds, 64-bit time
past wrap, invalid/missing/unsynchronized UTC, failed monotonic clock. ESP-IDF
production/bench compile both adapters; physical NVS space/latency and clock
sync still need verification. No storage capacity or atomic power-fail
guarantee inferred from a firmware build. No existing NVS calls migrated, no
graphics/display/touch changes. Follow-on #53 uses the port with its own
versioned transaction and boot recovery; #74/#73 integrate actual consumers
and define clock trust ownership. No production config/flash.
