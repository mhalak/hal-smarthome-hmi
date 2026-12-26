# Panel link recovery

On each join the station asks ESP-IDF to scan all available channels and
order matches by signal strength. This may add time to a join. It leaves
an established connection alone. No BSSID or preferred channel is stored.

The periodic `HMI_NET` trace separates `wifi_loss_s` and `loss_reason`
(last loss of an established IP link) from `join_reason` (current retries).
`radio_try_s` dates the latest stop attempt, including a failure, while
`radio_restarts` counts successful stops. Times are seconds since boot,
zero before the first event. A restart does not prove a successful join.

The station keeps its ordinary retry schedule. On the first eligible retry
after three minutes without association, the default event loop checks the
driver for an absent AP connection and cycles only the Wi-Fi radio. A scan
defers recovery. An association, including one awaiting DHCP, resets the
outage timer. Loss of the broker or stale source data alone never cycles
the radio. The station retains its configuration, netif and MQTT client.

Stop attempts are at least 15 minutes apart, including failed attempts.
After a successful stop, start follows the stop event or a three-second
fallback. A failed start retries every ten seconds. A missing start event
after a successful call has a five-second fallback. The tick only queues
work. Driver calls run outside the communication lock.

## Diagnostics / Link history

The diagnostics producer tracks IP readiness, subscribed MQTT connectivity
and data-source freshness independently. Only the source applies to RTU.
The newest 32 events are held in RAM until reboot. Repeated retries with
the same reason share an entry. Current durations survive row eviction.
The clock uses UTC (month-day and time) after synchronization and elapsed
boot time before that. Earlier events are dated from their monotonic offset.

The status sample interval is about one second. A driver loss timestamp
can reveal a brief interruption between samples. Several rapid transitions
may coalesce. Recovery time ends at the first observed good sample.
The restart counter records successful radio stops, not full-panel boots.
The history contains no network identifiers or credentials.

## Checks

Run the host link recovery, panel radio, diagnostics manager and status
model tests. On hardware, compare the serial connection events with the
history, including the channel and recovery time. Verify continued UI
updates during a broker outage. A normal connected run cannot demonstrate
recovery from prolonged disassociation. Test that case on an isolated bench.
