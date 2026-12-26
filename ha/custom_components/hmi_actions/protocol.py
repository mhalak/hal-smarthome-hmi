"""Single-panel HA action receiver. Payloads never determine the HA target."""
import re
from time import monotonic

# Accept exactly the bounded frame emitted by firmware, including field order.
_REQUEST = re.compile(
    r'\{"v":1,"id":"([0-9a-f]{32})","action":"softener\.start_regeneration",'
    r'"ts_ms":([1-9][0-9]{12})\}'
)


class Receiver:
    """One event loop, no offline queue and no automatic retries."""

    def __init__(self, panel, start):
        self.request_topic = f"hmi/{panel}/actions/v1/request"
        self.result_topic = f"hmi/{panel}/actions/v1/result"
        self.start = start
        self.busy = False
        self.last_id = None
        self.blocked_until = 0

    async def receive(self, payload, retained, now_ms):
        if retained or not isinstance(payload, str) or len(payload) > 160:
            return None
        match = _REQUEST.fullmatch(payload)
        if not match or abs(now_ms - int(match[2])) >= 5000:
            return None
        request_id = match[1]
        if request_id == self.last_id:
            return None
        if self.busy or monotonic() < self.blocked_until:
            return f"{request_id}:rejected"
        self.busy = True
        self.last_id = request_id
        try:
            outcome = await self.start(request_id)
            return f"{request_id}:{outcome}"
        finally:
            # Even a failed call may have reached the appliance.
            self.blocked_until = monotonic() + 300
            self.busy = False
