#!/usr/bin/env python3
"""Reference consumer for the read-only energy snapshot contract v1.

Transport independent: it takes an already-decoded snapshot (or None when
nothing was received), the consumer's notion of "now" and its config.
The firmware consumer and the eventual producer must agree with the shared
fixtures in shared/fixtures/energy/v1 (see docs in hmi/docs/architecture).
"""
import json
import math
import sys
from datetime import datetime, timezone
from pathlib import Path

CONTRACT = "smarthome.energy.snapshot/1"
KEYS = {"pv": "pv_power", "grid": "grid_power", "house": "house_power"}
MAX_ABS_W = 1_000_000  # plausibility limit; larger values are invalid, never clamped
QUALITIES = {"good", "unavailable", "bad"}
ENVELOPE = {"contract", "sent_at", "measurements"}
FIELDS = ("value", "unit", "sampled_at", "quality")
# v1 consumer defaults, decided 2026-12-04 (see energy-data-contract.md).
DEFAULT_CONFIG = {"stale_after_s": 30, "max_skew_s": 5, "battery": "absent"}


def _ts(value):
    if not isinstance(value, str):
        raise ValueError("timestamp must be a string")
    dt = datetime.fromisoformat(value.replace("Z", "+00:00"))
    if dt.tzinfo is None:
        raise ValueError("timestamp needs a timezone")
    return dt.astimezone(timezone.utc)


def snapshot_errors(snapshot):
    """Envelope problems that make the whole snapshot unusable.

    Any error here means every reading is invalid. Problems inside a single
    measurement (bad value, unit, timestamp, quality) only invalidate that
    reading and are handled by the consumer rules.
    """
    if not isinstance(snapshot, dict):
        return ["snapshot must be an object"]
    errs = [f"unknown field {k}" for k in sorted(set(snapshot) - ENVELOPE)]
    if snapshot.get("contract") != CONTRACT:
        errs.append(f"contract must be {CONTRACT}")
    try:
        _ts(snapshot.get("sent_at"))
    except (ValueError, TypeError):
        errs.append("sent_at must be a timestamp with timezone")
    ms = snapshot.get("measurements")
    if not isinstance(ms, dict):
        return errs + ["measurements must be an object"]
    for key, m in ms.items():
        if key not in KEYS.values():
            errs.append(f"unknown measurement {key}")
        elif not isinstance(m, dict):
            errs.append(f"{key} must be an object")
    return errs


def schema_errors(snapshot):
    """All structural problems of a snapshot; empty list means well-formed."""
    errs = snapshot_errors(snapshot)
    ms = snapshot.get("measurements") if isinstance(snapshot, dict) else None
    if not isinstance(ms, dict):
        return errs
    for key, m in ms.items():
        if not isinstance(m, dict):
            continue
        errs += [f"{key}.{f} is required" for f in FIELDS if f not in m]
        errs += [f"{key}.{f} is not allowed" for f in sorted(set(m) - set(FIELDS))]
        if m.get("quality") not in QUALITIES:
            errs.append(f"{key}.quality must be one of {sorted(QUALITIES)}")
    return errs


def _state(snapshot, key, cfg, now):
    """Return (state, value_w, sampled_at) for one measurement."""
    m = snapshot["measurements"].get(key) if isinstance(snapshot.get("measurements"), dict) else None
    if not isinstance(m, dict):
        return "missing", None, None
    q = m.get("quality")
    if q == "unavailable":
        return "missing", None, None
    if q != "good":
        return "invalid", None, None
    v = m.get("value")
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v) or abs(v) > MAX_ABS_W:
        return "invalid", None, None
    if m.get("unit") != "W":
        return "invalid", None, None
    if key in ("pv_power", "house_power") and v < 0:
        return "invalid", None, None
    try:
        t = _ts(m.get("sampled_at"))
    except (ValueError, TypeError):
        return "invalid", None, None
    age = (now - t).total_seconds()
    if age < -cfg["max_skew_s"]:
        return "invalid", None, None  # sampled in the future
    if age > cfg["stale_after_s"]:
        return "stale", None, t
    return "valid", v, t


def evaluate(snapshot, now, config):
    """Reduce a snapshot to what a display may show.

    Returns pv/grid/house states plus flow.grid. A zero is a valid reading;
    missing, stale and invalid are distinct and never shown as zero.
    """
    now_t = _ts(now)
    out = {}
    if snapshot is None:
        for name in KEYS:
            out[name] = {"state": "missing", "value_w": None}
        out["house"]["source"] = "none"
        out["flow"] = {"grid": "unknown"}
        return out
    if snapshot_errors(snapshot):
        for name in KEYS:
            out[name] = {"state": "invalid", "value_w": None}
        out["house"]["source"] = "none"
        out["flow"] = {"grid": "unknown"}
        return out
    parsed = {name: _state(snapshot, key, config, now_t) for name, key in KEYS.items()}
    for name in ("pv", "grid"):
        s, v, _ = parsed[name]
        out[name] = {"state": s, "value_w": v}
    hs, hv, _ = parsed["house"]
    house = {"state": hs, "value_w": hv, "source": "measured" if hs == "valid" else "none"}
    # Derive only when the house reading is absent (never to mask stale/invalid)
    # and the three-node, no-battery AC-side balance is valid.
    if hs == "missing" and config.get("battery") == "absent":
        (ps, pv, pt), (gs, gv, gt) = parsed["pv"], parsed["grid"]
        if ps == "valid" and gs == "valid" and abs((pt - gt).total_seconds()) <= config["max_skew_s"]:
            d = pv + gv
            if d < 0:
                house = {"state": "invalid", "value_w": None, "source": "none"}
            else:
                house = {"state": "valid", "value_w": d, "source": "derived"}
    out["house"] = house
    g = out["grid"]
    if g["state"] != "valid":
        flow = "unknown"
    else:
        flow = "import" if g["value_w"] > 0 else "export" if g["value_w"] < 0 else "zero"
    out["flow"] = {"grid": flow}
    return out


MAPPING_PATHS = {"gateway", "home_assistant", "modbus"}
NATIVE_SIGNS = {"same_as_contract", "inverted"}
HARDWARE_FIELDS = ("path", "device", "source_id", "native_unit", "scale_to_w",
                   "native_sign", "boundary", "cadence_s", "verified_by", "verified_on")


def mapping_errors(mapping):
    """Check the source mapping: unknown sources carry no invented values,
    verified sources are complete."""
    errs = []
    if mapping.get("contract") != CONTRACT:
        errs.append(f"contract must be {CONTRACT}")
    srcs = mapping.get("sources")
    if not isinstance(srcs, dict) or set(srcs) != set(KEYS.values()):
        return errs + [f"sources must list exactly {sorted(KEYS.values())}"]
    for key, src in srcs.items():
        extra = set(src) - set(HARDWARE_FIELDS) - {"status", "needed"}
        errs += [f"{key}.{f} is not a mapping field" for f in sorted(extra)]
        status = src.get("status")
        if status == "unknown":
            errs += [f"{key}.{f} must be null until verified" for f in HARDWARE_FIELDS if src.get(f) is not None]
            if not src.get("needed"):
                errs.append(f"{key}.needed must say what is missing")
        elif status == "verified":
            errs += [f"{key}.{f} is required when verified" for f in HARDWARE_FIELDS if src.get(f) in (None, "")]
            if src.get("path") is not None and src["path"] not in MAPPING_PATHS:
                errs.append(f"{key}.path must be one of {sorted(MAPPING_PATHS)}")
            if src.get("native_sign") is not None and src["native_sign"] not in NATIVE_SIGNS:
                errs.append(f"{key}.native_sign must be one of {sorted(NATIVE_SIGNS)}")
            for f in ("scale_to_w", "cadence_s"):
                v = src.get(f)
                if v is not None and (isinstance(v, bool) or not isinstance(v, (int, float)) or v <= 0):
                    errs.append(f"{key}.{f} must be a positive number")
        else:
            errs.append(f"{key}.status must be unknown or verified")
    return errs


def to_contract_w(raw, source):
    """Convert a raw source reading to contract watts (grid: + import, - export)."""
    if source.get("status") != "verified":
        raise ValueError("source is not verified; refusing to convert")
    w = raw * source["scale_to_w"]
    return -w if source["native_sign"] == "inverted" else w


def main(argv):
    root = Path(__file__).resolve().parents[1]
    fixtures = sorted((root / "shared/fixtures/energy/v1").glob("*.json"))
    bad = 0
    for p in fixtures:
        fx = json.loads(p.read_text(encoding="utf-8"))
        if evaluate(fx["snapshot"], fx["now"], fx["config"]) != fx["expect"]:
            print(f"MISMATCH {p.name}")
            bad += 1
    if not fixtures:
        print("no fixtures found")
        return 1
    print(f"Energy contract: {len(fixtures) - bad}/{len(fixtures)} fixtures match the reference consumer.")
    mapping = json.loads((root / "shared/config/energy_source_mapping.v1.json").read_text(encoding="utf-8"))
    merrs = mapping_errors(mapping)
    for e in merrs:
        print(f"MAPPING {e}")
    unknown = sorted(k for k, s in mapping["sources"].items() if s["status"] == "unknown")
    print(f"Source mapping: valid={not merrs}; unverified: {', '.join(unknown) or 'none'}.")
    return 1 if bad or merrs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
