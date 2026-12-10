#!/usr/bin/env python3
"""Reference consumer for the live MQTT energy update contract v1.

One MQTT topic carries one JSON message with every energy value
(hmi/docs/architecture/energy-update-contract.md). This module takes the
payload bytes of the latest message (or None when nothing arrived), how long
ago it arrived and the source timeout, and returns what a display may show.
The firmware consumer must reach the same ``expect`` for every fixture in
shared/fixtures/energy/update_v1.
"""
import json
import re
import sys
from decimal import Decimal
from pathlib import Path

CONTRACT = "smarthome.energy.update/1"
VERSION = 1
MAX_PAYLOAD = 2048
MAX_CONSUMERS = 8
MAX_NAME = 20
MAX_DEPTH = 8   # the message object is level 1
TIMEOUT_MS = (1000, 600000)
# Field: (minimum, maximum, decimals). Integer fields allow no decimals.
FIELDS = {
    "pv_w": (0, 1000000, 0),
    "grid_w": (-1000000, 1000000, 0),
    "house_w": (0, 1000000, 0),
    "l1_a": (0, 1000, 1),
    "l2_a": (0, 1000, 1),
    "l3_a": (0, 1000, 1),
    "l1_w": (-1000000, 1000000, 0),
    "l2_w": (-1000000, 1000000, 0),
    "l3_w": (-1000000, 1000000, 0),
    "pv_today_kwh": (0, 1000000, 3),
    "house_today_kwh": (0, 1000000, 3),
    "vt_kwh": (0, 1000000, 3),
    "nt_kwh": (0, 1000000, 3),
    "battery_w": (-1000000, 1000000, 0),
    "battery_pct": (0, 100, 1),
}
CONSUMER_W = (0, 1000000, 0)
KEYS = {"v", "consumers", *FIELDS}
_NUMBER = re.compile(r"-?(?:0|[1-9][0-9]*)(?:\.([0-9]+))?([eE][+-]?[0-9]+)?")
_NAME = re.compile(r"[ -~]{1,%d}" % MAX_NAME)


class _Num:
    """A JSON number kept as its source text, so decimals can be counted."""
    __slots__ = ("text",)

    def __init__(self, text):
        self.text = text


class _Reject(ValueError):
    pass


def _pairs(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise _Reject("duplicate key")
    return dict(pairs)


def _constant(name):
    raise _Reject("non-finite number")


def _depth(value):
    if isinstance(value, dict):
        return 1 + max((_depth(v) for v in value.values()), default=0)
    if isinstance(value, list):
        return 1 + max((_depth(v) for v in value), default=0)
    return 0


def _decode(payload):
    """Parse the payload or raise _Reject. Numbers stay as _Num."""
    if len(payload) > MAX_PAYLOAD:
        raise _Reject("payload larger than %d bytes" % MAX_PAYLOAD)
    try:
        text = payload.decode("utf-8")
    except UnicodeDecodeError:
        raise _Reject("payload is not UTF-8") from None
    if text.startswith("\ufeff"):
        raise _Reject("byte order mark")
    try:
        message = json.loads(text, object_pairs_hook=_pairs, parse_int=_Num, parse_float=_Num,
                             parse_constant=_constant)
    except json.JSONDecodeError:
        raise _Reject("payload is not one JSON value") from None
    except RecursionError:
        raise _Reject("nesting deeper than %d levels" % MAX_DEPTH) from None
    if _depth(message) > MAX_DEPTH:
        raise _Reject("nesting deeper than %d levels" % MAX_DEPTH)
    if not isinstance(message, dict):
        raise _Reject("message is not an object")
    version = message.get("v")
    if not isinstance(version, _Num) or version.text != str(VERSION):
        raise _Reject("v must be the integer %d" % VERSION)
    unknown = set(message) - KEYS
    if unknown:
        raise _Reject("unknown key")
    return message


def message_errors(payload):
    """Why a payload is rejected as a whole; empty when it is accepted.
    The messages name the rule, never a value from the payload."""
    try:
        _decode(payload)
    except _Reject as e:
        return [str(e)]
    return []


def _number(value, limits):
    """(state, value) for one field value that is present in the message."""
    if value is None:
        return "missing", None
    if not isinstance(value, _Num):
        return "invalid", None
    m = _NUMBER.fullmatch(value.text)
    low, high, decimals = limits
    if not m or m.group(2) is not None or len(m.group(1) or "") > decimals:
        return "invalid", None
    exact = Decimal(value.text)
    if not low <= exact <= high:
        return "invalid", None
    return "valid", int(exact) if exact == exact.to_integral_value() else float(exact)


def _consumers(value):
    """(state, items) for the consumers list; a structural fault invalidates the list."""
    if value is None:
        return "missing", None
    if not isinstance(value, list) or len(value) > MAX_CONSUMERS:
        return "invalid", None
    items, names = [], set()
    for entry in value:
        if not isinstance(entry, dict) or set(entry) != {"name", "w"}:
            return "invalid", None
        name = entry["name"]
        if not isinstance(name, str) or not _NAME.fullmatch(name) or name in names:
            return "invalid", None
        names.add(name)
        state, number = _number(entry["w"], CONSUMER_W)
        item = {"name": name, "state": state}
        if state == "valid":
            item["value"] = number
        items.append(item)
    return "valid", items


def _shown(state, value=None):
    return {"state": state, "value": value} if state == "valid" else {"state": state}


def evaluate(payload, age_ms, timeout_ms):
    """Reduce the latest message to display states.

    payload: bytes of the latest non-retained message, or None if none arrived.
    age_ms: time since it arrived. timeout_ms: the source timeout.
    """
    if payload is not None and not isinstance(payload, (bytes, bytearray)):
        raise TypeError("payload must be bytes or None")
    if not isinstance(age_ms, int) or age_ms < 0:
        raise ValueError("age_ms must be a non-negative integer")
    if not isinstance(timeout_ms, int) or not TIMEOUT_MS[0] <= timeout_ms <= TIMEOUT_MS[1]:
        raise ValueError("timeout_ms out of range")
    if payload is None:
        return {"message": "none", "fields": {k: _shown("missing") for k in FIELDS},
                "consumers": _shown("missing")}
    stale = age_ms > timeout_ms
    try:
        message = _decode(bytes(payload))
    except _Reject:
        state = "stale" if stale else "invalid"
        return {"message": "rejected", "fields": {k: _shown(state) for k in FIELDS},
                "consumers": _shown(state)}
    fields = {}
    for key, limits in FIELDS.items():
        state, value = _number(message.get(key), limits)
        fields[key] = _shown("stale" if stale and state != "missing" else state, value)
    state, items = _consumers(message.get("consumers"))
    if stale and state != "missing":
        consumers = _shown("stale")
    elif state == "valid":
        consumers = {"state": "valid", "items": items}
    else:
        consumers = _shown(state)
    return {"message": "accepted", "fields": fields, "consumers": consumers}


def _fixture_payload(fx):
    if "payload_hex" in fx:
        return bytes.fromhex(fx["payload_hex"])
    return None if fx["payload"] is None else fx["payload"].encode("utf-8")


def main(argv):
    root = Path(__file__).resolve().parents[1]
    fixtures = sorted((root / "shared/fixtures/energy/update_v1").glob("*.json"))
    bad = 0
    for p in fixtures:
        fx = json.loads(p.read_text(encoding="utf-8"))
        if evaluate(_fixture_payload(fx), fx["age_ms"], fx["timeout_ms"]) != fx["expect"]:
            print(f"MISMATCH {p.name}")
            bad += 1
    if not fixtures:
        print("no fixtures found")
        return 1
    print(f"Energy update contract: {len(fixtures) - bad}/{len(fixtures)} fixtures match the reference consumer.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
