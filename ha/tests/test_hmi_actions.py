"""Exercise a local HA service registry without a running broker or appliance."""
import json
from pathlib import Path
from unittest.mock import AsyncMock, Mock, patch

import pytest
import voluptuous as vol
from homeassistant.components import mqtt
from homeassistant.core import HomeAssistant, SupportsResponse
from homeassistant.exceptions import HomeAssistantError, ServiceValidationError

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
