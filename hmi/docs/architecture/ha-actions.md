# HMI actions v1

The commissioned Water panel can ask Home Assistant to start regeneration
on one softener. The panel does not store a Home Assistant token, choose a
device or speak to Bosch. The default action is
`softener.start_regeneration`. Service records require additional site bindings. The valve and Cabinet channels are unchanged.

## Commissioning

1. Confirm that the Bosch integration provides `bosch_homecom.start_regeneration`
   with optional responses, `device_id` and `request_id`. Select the HA device
   registry ID of the softener, not a sensor or a manufacturer serial number.
2. Use the existing [commissioned panel profile](gateway-relay.md) with
   `CONFIG_HMI_HA_REGENERATION=y`. Standard live, bench and hwtest builds
   leave this off. The paired panel identity and broker checks apply to
   the result subscription. Use a dedicated authenticated TLS account and
   the same MQTT client ID as the panel. Keep private settings out of Git.
3. Restrict publish permissions on `hmi/<panel>/actions/v1/request` to that
   panel and on `hmi/<panel>/actions/v1/result` to HA. Grant the reverse
   subscriptions. Deny retained writes and clear any retained packets before
   commissioning. The broker is responsible for authenticating publishers.
   Do not grant a general command wildcard.
4. Install [hmi_actions](../../../ha/custom_components/hmi_actions) under the
   HA configuration directory's `custom_components`. Configure MQTT first.
   Add the following to configuration.yaml using private values, check the
   configuration and restart HA. This synthetic example cannot address a
   real device.

   ~~~yaml
   hmi_actions:
     panel: "panel-test"
     device_id: "ffffffffffffffffffffffffffffffff"
   ~~~

5. Check [Water v1](water-update-contract.md) readings. Display the Softener
   popup with a fresh dry supply, relay on and no closed valve feedback.
   A known idle softener needs zero progress and regeneration off. Holiday
   remains visible and does not by itself indicate an active cycle. HA
   refreshes the device and verifies writability and idle state before the
   write. Unknown, held and stale values cannot enable the action.
6. Verify read-only and short-touch behavior first. Holding **Regenerate**
   for two seconds requests a real cycle. Only perform that test when
   authorized. A matching HA acknowledgement means **Request accepted**.
   Only live device telemetry shows **Regeneration active**. The Bosch
   integration owns regeneration events, including automatic starts.

## Delivery and failure handling

See the [shared test exchange](../../../shared/fixtures/softener-action-v1.json).
Send compact ASCII JSON in the exact field order shown, QoS 0, retain false.
The ID is 16 random bytes in lowercase hex. The timestamp is trusted UTC
in milliseconds. The panel checks Water again on dispatch, expires queued
work after one second and never resends. Link loss cancels queued work.
HA ignores retained, malformed, duplicate and out-of-window requests
(absolute clock difference of 5 seconds or more), and ignores input during
the first 5 seconds of setup. It accepts no extra arguments or HA service
names from the wire.

The reply is the exact ID plus `:requested`, `:rejected` or `:unknown`.
Only an explicit matching service response counts as requested. After
60 seconds without a reply, the panel reports an unconfirmed start. Check
actual device state before any new attempt. The receiver blocks another
call during execution and for five minutes after it returns, including
uncertain outcomes. No request is retained or queued for reconnect.
A broker subscription alone does not establish receiver availability.

## Offline validation

Run `python -m unittest discover -s hmi/tests/unit -p test_softener_action.py`
for both protocol endpoints. The `ha-integration` CI job uses Python 3.14
on Linux. To reproduce it in a clean virtual environment, run

```sh
python -m pip install -r ha/requirements-test.txt
python -m pytest -q --disable-socket --allow-unix-socket ha/tests
```

The tests use a local HA service registry with mocked MQTT and device outputs.
The test process permits Unix sockets for asyncio and blocks network sockets.

## Water maintenance records

Optional keys inside the existing HA configuration (synthetic equipment IDs,
in filter order):

~~~yaml
hmi_actions:
  panel: "panel-test"
  device_id: "ffffffffffffffffffffffffffffffff"
  water_filters: [example_coarse, example_fine, example_carbon]
  salt_refill: true
~~~

Configure only after checking the three HAL Maintenance equipment IDs and
the meter assigned to each filter. To record a real replacement, hold
**Replace filter** for two seconds. Actions `filter1.replace`,
`filter2.replace`, and `filter3.replace` invoke `hal_maintenance.record`
with the corresponding local equipment ID and action `replaced`. HA supplies
the timestamp and current meter reading. A missing installation baseline
stays unknown until an actual service is recorded. Do not invent a reading.

Holding **Log 20 kg** records one bag with `softener.salt20`. Only the
commissioned Bosch device's local salt button and cumulative sensor are
eligible. The receiver checks the 20 kg increase and a changed refill time.
This records maintenance without initiating regeneration. Service replies
use the original request ID with `:recorded`, `:rejected` or `:unknown`.
No automatic retries. Each filter has a separate five-minute guard.
After a confirmed bag, wait 15 seconds before logging a second bag.

The existing result topic also carries a non-retained service snapshot every
15 seconds and after a confirmed write. Example:

~~~text
WM1:1111:1R202612241230:S+202612221405
~~~

Four capability bits represent the three filter slots and salt in order.
Up to six newest rows follow. Each uses the HA local timestamp YYYYMMDDHHMM.
The codes are 1I to 3I for installation, 1R to 3R for replacement and S+
for the most recent Bosch bag. Only the latest refill time is available.
No private notes or entity identifiers cross this interface. A disconnect
or 45 seconds without a snapshot invalidates the log and inhibits recording.
Both the action and current Water telemetry are checked again at dispatch.
The valve and Cabinet bindings are independent.
