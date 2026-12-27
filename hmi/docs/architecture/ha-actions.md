# HMI actions v1

The commissioned Water panel can ask Home Assistant to start regeneration
on one softener. The panel does not store a Home Assistant token, choose a
device or speak to Bosch. The only mapped action is
`softener.start_regeneration`. The valve and Cabinet channels are unchanged.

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
for both protocol endpoints. In an environment with Home Assistant,
pytest and pytest-asyncio, run `python -m pytest ha/tests/test_hmi_actions.py`
for the HA service boundary. These tests use no live broker or equipment.
