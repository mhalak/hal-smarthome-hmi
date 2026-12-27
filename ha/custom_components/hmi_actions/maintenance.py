"""Only locally bound equipment can receive service records."""
import asyncio
from datetime import datetime
import math

from homeassistant.exceptions import HomeAssistantError, ServiceValidationError
from homeassistant.helpers import entity_registry as er
from homeassistant.util import dt as dt_util


def entry(code, stamp):
    if not isinstance(stamp, str):
        return None
    try:
        when = datetime.fromisoformat(stamp)
        if when.tzinfo is None:
            return None
        return when, code + dt_util.as_local(when).strftime("%Y%m%d%H%M")
    except (ValueError, OverflowError):
        return None


class Maintenance:
    def __init__(self, hass, site):
        self.hass = hass
        self.site = site
        self.filters = site.get("water_filters", [])

    def salt_entities(self):
        if not self.site.get("salt_refill"):
            return None
        entries = er.async_entries_for_device(er.async_get(self.hass), self.site["device_id"])
        bosch = {item.unique_id: item.entity_id for item in entries
                 if item.platform == "bosch_homecom" and not item.disabled_by}
        for key, button in bosch.items():
            if key.endswith("-sw1-log-salt-bag") and button.startswith("button."):
                sensor = bosch.get(key.removesuffix("log-salt-bag") + "salt-added", "")
                if sensor.startswith("sensor.") and self.hass.states.get(button) is not None:
                    return button, sensor
        return None

    def salt_total(self, sensor):
        state = self.hass.states.get(sensor)
        if state is None:
            return None
        try:
            total = float(state.state)
        except (ValueError, TypeError):
            return None
        if not math.isfinite(total) or total < 0:
            return None
        return total, state.attributes.get("last_refill")

    async def refill(self):
        pair = self.salt_entities()
        before = pair and self.salt_total(pair[1])
        if not before or not self.hass.services.has_service("button", "press"):
            return "rejected"
        await self.hass.services.async_call("button", "press", {"entity_id": pair[0]}, blocking=True)
        # The Bosch sensor listens to its local bag event. Never repeat the press.
        for _ in range(10):
            after = self.salt_total(pair[1])
            if (after and after[0] == before[0] + 20 and after[1] != before[1]
                    and entry("S+", after[1])):
                return "recorded"
            await asyncio.sleep(0.1)
        return "unknown"

    async def record(self, action):
        try:
            if action == "softener.salt20":
                return await self.refill()
            for i, equipment in enumerate(self.filters, 1):
                if action != f"filter{i}.replace":
                    continue
                if not self.hass.services.has_service("hal_maintenance", "record"):
                    return "rejected"
                reply = await self.hass.services.async_call(
                    "hal_maintenance", "record",
                    {"equipment": equipment, "action": "replaced", "confirm": True},
                    blocking=True, return_response=True,
                )
                saved = reply.get("record") if isinstance(reply, dict) else None
                if (isinstance(saved, dict) and saved.get("action") == "replaced"
                        and saved.get("id") and entry("R", saved.get("occurred_at"))):
                    return "recorded"
                return "unknown"
            return "rejected"
        except ServiceValidationError:
            return "rejected"
        except (HomeAssistantError, TimeoutError):
            return "unknown"

    async def snapshot(self):
        flags = ["0"] * 4
        rows = []
        services = self.hass.services
        for i, equipment in enumerate(self.filters):
            if not services.has_service("hal_maintenance", "history"):
                break
            try:
                reply = await services.async_call(
                    "hal_maintenance", "history", {"equipment": equipment},
                    blocking=True, return_response=True,
                )
            except (HomeAssistantError, TimeoutError):
                continue
            if not isinstance(reply, dict) or not isinstance(reply.get("records"), list):
                continue
            flags[i] = "1" if services.has_service("hal_maintenance", "record") else "0"
            # HAL Maintenance returns records in chronological order.
            found = 0
            for record in reversed(reply["records"]):
                if not isinstance(record, dict):
                    continue
                kind = {"installed": "I", "replaced": "R"}.get(record.get("action"))
                row = kind and entry(str(i + 1) + kind, record.get("occurred_at"))
                if row:
                    rows.append(row)
                    found += 1
                    if found == 6:
                        break
        pair = self.salt_entities()
        salt = pair and self.salt_total(pair[1])
        if salt:
            flags[3] = "1"
            row = entry("S+", salt[1])
            if row:
                rows.append(row)
        recent = sorted(rows, key=lambda row: row[0], reverse=True)[:6]
        return "WM1:" + "".join(flags) + "".join(":" + text for _, text in recent)
