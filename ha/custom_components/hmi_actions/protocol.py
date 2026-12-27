"""Single-panel HA action receiver. Payloads never determine the HA target."""
import re
from time import monotonic

# Accept exactly the bounded frame emitted by firmware, including field order.
_REQUEST = re.compile(
    r'\{"v":1,"id":"([0-9a-f]{32})","action":"(softener\.start_regeneration|filter[123]\.replace|softener\.salt20)",'
    r'"ts_ms":([1-9][0-9]{12})\}'
)


class Receiver:
    """One event loop, no offline queue and no automatic retries."""

    def __init__(self, panel, start, record=None):
        self.request_topic = f"hmi/{panel}/actions/v1/request"
        self.result_topic = f"hmi/{panel}/actions/v1/result"
        self.start = start
        self.busy = False
        self.record = record
        self.last_id = {}
        self.blocked_until = {}

    async def receive(self, payload, retained, now_ms):
        if retained or not isinstance(payload, str) or len(payload) > 160:
            return None
        match = _REQUEST.fullmatch(payload)
        if not match or abs(now_ms - int(match[3])) >= 5000:
            return None
        request_id, action = match[1], match[2]
        regen = action == "softener.start_regeneration"
        if (not regen and not self.record) or request_id in self.last_id.values():
            return None
        if self.busy or monotonic() < self.blocked_until.get(action, 0):
            return f"{request_id}:rejected"
        self.busy = True
        self.last_id[action] = request_id
        try:
            outcome = await self.start(request_id) if regen else await self.record(action)
            return f"{request_id}:{outcome}"
        finally:
            # Unknown outcomes also block a second call. Separate filter slots
            # allow all three cartridges to be recorded during one service.
            self.blocked_until[action] = monotonic() + (15 if action == "softener.salt20" else 300)
            self.busy = False
