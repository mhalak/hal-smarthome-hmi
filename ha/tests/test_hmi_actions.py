"""Exercise a local HA service registry without a running broker or appliance."""
import json
from pathlib import Path
from unittest.mock import AsyncMock, Mock, patch

import pytest
from homeassistant.components import mqtt
from homeassistant.core import HomeAssistant, SupportsResponse
from homeassistant.exceptions import HomeAssistantError, ServiceValidationError
# HA installs its schema compatibility module during import. Use that same
# Invalid class for the component and the rejection assertions below.
import voluptuous as vol

from ha.custom_components import hmi_actions as component

FIX = json.loads((Path(__file__).resolve().parents[2] /
                  "shared/fixtures/softener-action-v1.json").read_text())
DEVICE = "f" * 32
CONFIG = {"hmi_actions": {"panel": FIX["panel"], "device_id": DEVICE}}


def test_site_binding():
    assert component.CONFIG_SCHEMA(CONFIG) == CONFIG
    for bad in ({"panel": "panel/+"}, {"device_id": ""}, {"action": "switch.turn_on"}):
        with pytest.raises(vol.Invalid):
            component.CONFIG_SCHEMA({"hmi_actions": {**CONFIG["hmi_actions"], **bad}})


@pytest.mark.parametrize("outcome", ["requested", "unavailable", "blocked", "timeout", "wrong_id"])
@pytest.mark.asyncio
async def test_mqtt_to_bosch(tmp_path, outcome):
    hass = HomeAssistant(str(tmp_path))
    calls = []

    async def start(call):
        calls.append(call.data)
        if outcome == "blocked":
            raise ServiceValidationError("busy")
        if outcome == "timeout":
            raise HomeAssistantError("unconfirmed")
        result = {"status": "requested", **call.data}
        if outcome == "wrong_id":
            result["request_id"] = "different"
        return result

    if outcome != "unavailable":
        hass.services.async_register("bosch_homecom", "start_regeneration", start,
                                     supports_response=SupportsResponse.OPTIONAL)

    now = FIX["request"]["ts_ms"]
    message = mqtt.ReceiveMessage(topic=FIX["request_topic"], qos=0, retain=False,
                                  subscribed_topic=FIX["request_topic"], timestamp=now / 1000,
                                  payload=json.dumps(FIX["request"], separators=(",", ":")))
    with (patch.object(component, "time_ns", return_value=(now-6000)*1000000) as clock,
          patch.object(mqtt, "async_subscribe", new_callable=AsyncMock) as subscribe,
          patch.object(mqtt, "async_publish", new_callable=AsyncMock) as publish):
        subscribe.return_value = Mock()
        assert await component.async_setup(hass, CONFIG)
        assert subscribe.await_args.args[:2] == (hass, FIX["request_topic"])
        receive = subscribe.await_args.args[2]
        await receive(message)
        publish.assert_not_awaited()
        clock.return_value = now*1000000
        await receive(message)
        await receive(message)
        expected = {"device_id": DEVICE, "request_id": FIX["request"]["id"]}
        assert calls == ([] if outcome == "unavailable" else [expected])
        status = {"unavailable": "rejected", "blocked": "rejected",
                  "timeout": "unknown", "wrong_id": "unknown"}.get(outcome, outcome)
        publish.assert_awaited_once_with(hass, FIX["result_topic"],
                                         FIX["request"]["id"] + ":" + status,
                                         qos=0, retain=False)
        await hass.async_stop(force=True)
        subscribe.return_value.assert_called_once_with()


@pytest.mark.asyncio
async def test_filter_history_and_confirmation():
    from ha.custom_components.hmi_actions.maintenance import Maintenance
    hass = Mock()
    hass.services.async_call = AsyncMock()
    hass.services.has_service.return_value = True
    site = {**CONFIG["hmi_actions"], "water_filters": ["test_a", "test_b", "test_c"]}
    service = Maintenance(hass, site)
    call = hass.services.async_call
    entry = {"id": "test", "action": "replaced", "meter_m3": 0,
             "occurred_at": "2026-03-02T10:00:00+00:00", "note": "private"}
    call.return_value = {"record": entry}
    assert await service.record("filter2.replace") == "recorded"
    call.assert_awaited_once_with("hal_maintenance", "record",
                                  {"equipment": "test_b", "action": "replaced", "confirm": True},
                                  blocking=True, return_response=True)
    call.return_value = {"record": {}}
    assert await service.record("filter1.replace") == "unknown"
    call.side_effect = ServiceValidationError("meter unavailable")
    assert await service.record("filter1.replace") == "rejected"
    call.side_effect = HomeAssistantError("write uncertain")
    assert await service.record("filter3.replace") == "unknown"
    call.side_effect = None
    call.return_value = {"records": [entry]}
    log = await service.snapshot()
    assert log.startswith("WM1:1110:1R") and len(log) == 53 and "private" not in log
    call.side_effect = HomeAssistantError("offline")
    assert await service.snapshot() == "WM1:0000"
    assert await service.record("softener.salt20") == "rejected"
    with pytest.raises(vol.Invalid):
        component.CONFIG_SCHEMA({"hmi_actions": {**site, "water_filters": ["a","a","b"]}})


@pytest.mark.asyncio
async def test_salt_confirmation():
    from ha.custom_components.hmi_actions.maintenance import Maintenance
    hass = Mock()
    service = Maintenance(hass, {**CONFIG["hmi_actions"], "salt_refill": True})
    pair = ("button.test_bag", "sensor.test_total")
    call = hass.services.async_call = AsyncMock()
    with patch.object(service, "salt_entities", return_value=pair):
        total = Mock(state="0", attributes={"last_refill": None})
        hass.states.get.return_value = total
        async def change(*args, **kwargs):
            total.state = "20"
            total.attributes["last_refill"] = "2026-05-01T10:15:00+00:00"
        call.side_effect = change
        assert await service.record("softener.salt20") == "recorded"
        call.assert_awaited_once_with("button", "press", {"entity_id": pair[0]}, blocking=True)
        assert (await service.snapshot()).startswith("WM1:0001:S+")
        total.state = "unavailable"
        assert await service.record("softener.salt20") == "rejected"
        assert call.await_count == 1


@pytest.mark.asyncio
async def test_service_bridge(tmp_path):
    hass = HomeAssistant(str(tmp_path))
    config = {"hmi_actions": {**CONFIG["hmi_actions"], "water_filters": ["one", "two", "three"]}}
    saved = []

    async def record(call):
        assert call.data["equipment"] == "three" and call.data["confirm"] is True
        item = {"id": "test", "action": "replaced", "occurred_at": "2026-03-02T10:00:00+00:00"}
        saved.append(item)
        return {"record": item}

    async def history(call):
        return {"records": saved if call.data["equipment"] == "three" else []}

    hass.services.async_register("hal_maintenance", "record", record,
                                 supports_response=SupportsResponse.OPTIONAL)
    hass.services.async_register("hal_maintenance", "history", history,
                                 supports_response=SupportsResponse.ONLY)
    now = FIX["request"]["ts_ms"]
    message = mqtt.ReceiveMessage(topic=FIX["request_topic"], qos=0, retain=False,
                                  subscribed_topic=FIX["request_topic"], timestamp=now / 1000,
                                  payload=json.dumps({**FIX["request"], "action": "filter3.replace"},
                                                     separators=(",", ":")))
    with (patch.object(component, "time_ns", return_value=(now-6000)*1000000) as clock,
          patch.object(mqtt, "async_subscribe", new_callable=AsyncMock) as subscribe,
          patch.object(mqtt, "async_publish", new_callable=AsyncMock) as publish):
        subscribe.return_value = Mock()
        assert await component.async_setup(hass, component.CONFIG_SCHEMA(config))
        clock.return_value = now*1000000
        receive = subscribe.await_args.args[2]
        await receive(message)
        await receive(message)
        assert len(saved) == 1
        replies = [c.args[2] for c in publish.await_args_list]
        assert replies[0] == FIX["request"]["id"] + ":recorded"
        assert replies[1].startswith("WM1:1110:3R")
        await hass.async_stop(force=True)
