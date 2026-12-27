"""Commission a single HMI panel for one Bosch softener in Home Assistant."""
import logging
from time import time_ns
from datetime import timedelta

from homeassistant.helpers.event import async_track_time_interval
from .maintenance import Maintenance

import voluptuous as vol
from homeassistant.components import mqtt
from homeassistant.const import EVENT_HOMEASSISTANT_STOP
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError, ServiceValidationError

from .protocol import Receiver

DOMAIN = "hmi_actions"
_LOGGER = logging.getLogger(__name__)
CONFIG_SCHEMA = vol.Schema({
    DOMAIN: vol.Schema({
        vol.Required("panel"): vol.All(str, vol.Match(r"^[A-Za-z0-9_.-]{1,32}\Z")),
        vol.Optional("water_filters"): vol.All([vol.Match(r"^[a-z0-9_]+\Z")],
                                                vol.Length(min=3, max=3), vol.Unique()),
        vol.Optional("salt_refill"): bool,
        vol.Required("device_id"): vol.All(str, vol.Match(r"^[0-9a-f]{32}\Z")),
    }),
}, extra=vol.ALLOW_EXTRA)


async def async_setup(hass: HomeAssistant, config: dict) -> bool:
    """Bind the allowlisted action and device locally."""
    if DOMAIN not in config:
        return True
    site = config[DOMAIN]

    async def start(request_id):
        if not hass.services.has_service("bosch_homecom", "start_regeneration"):
            return "rejected"
        try:
            result = await hass.services.async_call(
                "bosch_homecom", "start_regeneration",
                {"device_id": site["device_id"], "request_id": request_id},
                blocking=True, return_response=True,
            )
        except ServiceValidationError:
            return "rejected"
        except (HomeAssistantError, TimeoutError):
            _LOGGER.warning("Regeneration request unconfirmed")
            return "unknown"
        if (isinstance(result, dict) and result.get("status") == "requested"
                and result.get("request_id") == request_id
                and result.get("device_id") == site["device_id"]):
            return "requested"
        return "unknown"

    maintenance = Maintenance(hass, site) if site.get("water_filters") or site.get("salt_refill") else None
    receiver = Receiver(site["panel"], start, maintenance.record if maintenance else None)
    refreshing = False

    async def refresh(_when=None):
        nonlocal refreshing
        if refreshing or not maintenance or hass.is_stopping:
            return
        refreshing = True
        try:
            payload = await maintenance.snapshot()
            await mqtt.async_publish(hass, receiver.result_topic, payload, qos=0, retain=False)
        finally:
            refreshing = False

    # A previous HA process may already have acted on any pre-start frame.
    started_ms = time_ns() // 1_000_000

    async def receive(msg: mqtt.ReceiveMessage) -> None:
        now = time_ns() // 1_000_000
        if now - started_ms < 5000:
            return
        result = await receiver.receive(msg.payload, msg.retain, now)
        if result is not None:
            await mqtt.async_publish(hass, receiver.result_topic, result, qos=0, retain=False)
            if result.endswith(":recorded"):
                await refresh()

    unsubscribe = await mqtt.async_subscribe(hass, receiver.request_topic, receive, qos=0)

    cancel = async_track_time_interval(hass, refresh, timedelta(seconds=15)) if maintenance else None

    @callback
    def stop(_event):
        unsubscribe()
        if cancel:
            cancel()

    hass.bus.async_listen_once(EVENT_HOMEASSISTANT_STOP, stop)
    return True
