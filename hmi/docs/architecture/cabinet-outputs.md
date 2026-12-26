# Manual Cabinet outputs

The inventory is read-only. A commissioned gateway profile and dedicated panel identity are required for control. Without either control option, the panel has no command port. The shared popup's two-second hold, cancellation when the pointer leaves the action, and single-output selection apply to both modes. Keep credentials, permissions and deployment files outside the checkout.

## Gateway-authorized MQTT control

Enable `-DHMI_CABINET_MQTT_COMMANDS=ON` for a commissioned panel. This option is off by default. It takes precedence over direct output routes. No ordinary output needs a compiled MQTT topic. An existing private route file can still identify the dedicated Water control. In this mode only its `CAB_WATER` entries are used. A partial match of that ID or address blocks generic commands. Protected outputs must also be excluded by the gateway. The HMI never sends a group, toggle, raw register command or automatic retry.

The controller owns an explicit private permission list bound to the active read routes. The HMI publishes only to the panel's `hmi/<panel>/cabinet/v1/command` topic and receives offers and acknowledgements on `hmi/<panel>/cabinet/v1/result`. These permissions are additional to `view` and `feedback`. Denying the optional result subscription leaves readback operational. The Modbus server role and GMR register map stay unchanged.

### Version 1 frames

Both topics use one 24-byte, big-endian binary frame, QoS 0, retain false. See the [shared synthetic vectors](../../../shared/fixtures/cabinet/commands_v1.json).

| Byte offset | Width | Field |
| --- | --- | --- |
| 0, 4, 8 | 4 each | GMR session, revision and map ID |
| 12 | 2 | Relay number from popup slot zero |
| 14 | 8 | Opaque nonzero ticket |
| 22 | 1 | Observed bit in an offer, requested bit otherwise |
| 23 | 1 | 0 command, 1 offer, 2 accepted, 3 rejected |

An open relay popup sets flag 0x04. The HMI samples the view identity and bit together. Control requires a matching offer and valid feedback younger than 1500 ms. A confirmed output can still be displayed as read-only when the gateway gives no permission. Each ticket lasts at most two seconds. A duplicate never refreshes its deadline. The gateway renews offers during a hold, accepting either in-flight ticket until its original expiry. Using one invalidates both. A change in the displayed bit or the GMR feedback session cancels the gesture, even if the new reading arrives before the next screen refresh. Start a new hold after recovery. Renewing a ticket in the same session does not interrupt a continuous hold.

Between measurements, a valid, matching offer can keep the hold button active while the output remains read-only. After two seconds of continuous contact, the popup displays `Keep holding...` if the sample is too old. It allows up to 1500 ms more for fresh feedback, without extending the ticket or sample lifetime. Only a pointer event on the same button can finish the gesture. Releasing, dragging away, losing contact, closing the popup, losing permission or reaching the deadline cancels the hold. A later update cannot submit the command.

After the hold, the MQTT task rechecks the popup, bit, ticket, link and 750 ms queue deadline. It publishes only the opposite bit and consumes the offer. An accepted response leaves both buttons disabled while the panel checks the output. Only a fresh, matching GMR sample taken after dispatch can display confirmation. The board and relay indicators remain driven exclusively by GMR feedback. A rejection or eight-second timeout requires reopening the popup. Closing revokes a queued command. It cannot retract a publication already sent.

## Legacy per-output profile

With gateway-authorized control off, the private build parameter `HMI_CABINET_ROUTES_FILE` points to an independently verified list outside the checkout. This legacy mode requires the file. The following example uses synthetic identifiers.

    CAB_OUTPUT("R501","S31/O1","fixture/one"),
    CAB_WATER("R503","S31/O3","fixture/protected"),

Verify the relay ID, Modbus address, discovery payloads (0 and 1), state and command topics, broker ACL and gateway interlocks before enabling a route. No wildcards or duplicate routes. A protected route must match the configured Water topic and never publishes to a direct set topic. Unmatched records, spares, warnings and group diagrams cannot dispatch. An issue reference alone is not a warning. A confirmed output may have an undocumented load.

Tap the relay to open its shared popup. Only that popup subscribes to an ordinary output. A retained value is labeled last reported. It can select the opposite explicit command in the commissioned profile but cannot confirm an action. Hold the enabled button for two seconds without leaving it. The MQTT task rechecks the route, current value and connection before one QoS 0 non-retained publish. No batch operations, toggles, automatic retries or publications at boot. Only a new matching state on that route after dispatch indicates output feedback. It does not establish a mechanical position or identify which controller caused the change.

The queue expires after 750 ms. Missing confirmation is reported after eight seconds. Values older than 15 seconds are cached and become unusable at 60 seconds. Reopen the popup to resubscribe. A disconnect invalidates the session. Restrict panel publishes to exactly commissioned topics at the broker and leave interlocks in the gateway.

### Continuity of manual Water actions

On a commissioned profile with manual Water requests, the Cabinet popup binds a press to the current period of uninterrupted permission for the same action. GMR assigns this identity locally. A valid renewal before the control timeout preserves it. A disconnect, invalid reading, gap of at least 15 seconds, loss of eligibility or relay change requires a new press. The application and transport check continuity before queueing, and the protected dispatcher checks again before sending. The identity grants no permission, adds no wire field and does not change the separate Water DISARM gesture.
