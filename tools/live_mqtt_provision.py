"""Generate a private ESP-IDF NVS image for the live-only comm_cfg partition.

No device or broker access; never include the input/output in source control.
"""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import yaml

PARTITION_SIZE = 0x6000
ROOT = Path(__file__).resolve().parents[1]
REQUIRED = {"wifi_ssid", "wifi_pass", "mqtt_uri"}
# One topic carries every energy value as smarthome.energy.update/1 (#104).
TOPICS = ("t_energy",)
# Per-signal and heartbeat topics of older configurations: still accepted (and checked) in
# an input so an old backup loads, but dropped, because the HMI no longer has them.
LEGACY_TOPICS = ("t_hb", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8")
OPTIONAL = {"hb_ms", "mqtt_user", "mqtt_pass", "mqtt_cid", *TOPICS, *LEGACY_TOPICS}


def config_rows(config):
    """Fail closed; errors identify fields but never contain their values."""
    if not isinstance(config, dict) or not REQUIRED <= config.keys() or config.keys() - REQUIRED - OPTIONAL:
        raise ValueError("Missing or unsupported configuration keys")
    result = {"transport": "mqtt", "hb_ms": str(config.get("hb_ms", 30000))}
    for key in sorted(config.keys() - {"hb_ms"}):
        value = config[key]
        limits = {"wifi_ssid": (1, 32), "wifi_pass": (8, 63), "mqtt_uri": (1, 127),
                  "mqtt_user": (1, 63), "mqtt_pass": (1, 63), "mqtt_cid": (1, 32)}
        lo, hi = limits.get(key, (1, 95))
        if not isinstance(value, str) or not lo <= len(value.encode("utf-8")) <= hi:
            raise ValueError("Invalid length/type: " + key)
        if not all(32 <= ord(ch) <= 126 for ch in value):
            raise ValueError("Unsupported character: " + key)
        if (key in TOPICS or key in LEGACY_TOPICS) and any(ch in " #+" for ch in value):
            raise ValueError("Topic must be exact: " + key)
        if key in LEGACY_TOPICS:
            continue
        if key == "mqtt_uri":
            m = re.fullmatch(r"mqtts?://[A-Za-z0-9.-]+(?::([0-9]{1,5}))?", value)
            if not m or (m[1] and not 1 <= int(m[1]) <= 65535):
                raise ValueError("Invalid broker URI")
        if key == "mqtt_cid" and not re.fullmatch(r"[A-Za-z0-9_-]+", value):
            raise ValueError("Invalid client ID")
        result[key] = value
    hb = result["hb_ms"]
    if not re.fullmatch(r"[0-9]{1,6}", hb) or not 1000 <= int(hb) <= 600000:
        raise ValueError("Invalid heartbeat timeout")
    if "mqtt_pass" in result and "mqtt_user" not in result:
        raise ValueError("MQTT username required with password")
    return result


def unique_pairs(items):
    result = {}
    for key, value in items:
        if not isinstance(key, str) or key in result:
            raise ValueError("Duplicate or non-string configuration key")
        result[key] = value
    return result


class ConfigLoader(yaml.BaseLoader):
    """Scalar strings only; no implicit boolean/date conversion."""


def unique_mapping(loader, node):
    return unique_pairs(loader.construct_pairs(node, deep=True))


ConfigLoader.add_constructor("tag:yaml.org,2002:map", unique_mapping)


def load_config(path):
    with path.open("rb") as stream:
        data = stream.read(8193)
    if len(data) > 8192:
        raise ValueError("Configuration too large")
    if path.suffix.lower() == ".json":
        config = json.loads(data, object_pairs_hook=unique_pairs)
    elif path.suffix.lower() in (".yaml", ".yml"):
        try:
            # Reject aliases, anchors and explicit tags before construction.
            for event in yaml.parse(data):
                if getattr(event, "anchor", None) or getattr(event, "tag", None):
                    raise ValueError("YAML anchors and tags are unsupported")
            document = yaml.load(data, Loader=ConfigLoader)
        except yaml.YAMLError:
            raise ValueError("Invalid YAML") from None
        if (not isinstance(document, dict)
                or set(document) != {"schema_version", "complete", "communication"}
                or document["schema_version"] != "1" or document["complete"] != "true"):
            raise ValueError("Unsupported or incomplete backup")
        config = document["communication"]
    else:
        raise ValueError("Expected JSON or YAML configuration")
    config_rows(config)
    return config


def export_yaml(config, include_secrets=False):
    rows = config_rows(config)
    rows.pop("transport")
    rows["hb_ms"] = int(rows["hb_ms"])
    if not include_secrets:
        rows.pop("wifi_pass")
        rows.pop("mqtt_pass", None)
    return yaml.safe_dump({"schema_version": 1, "complete": include_secrets,
                           "communication": rows}, sort_keys=False)


def write_private(path, data):
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as stream:
        stream.write(data)


def write_csv(stream, rows):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(("key", "type", "encoding", "value"))
    writer.writerow(("comm", "namespace", "", ""))
    for key, value in rows.items():
        writer.writerow((key, "data", "string", value))


def private_path(path):
    path = path.resolve()
    if path.is_relative_to(ROOT) or any((p / ".git").exists() for p in path.parents):
        raise ValueError("Keep provisioning files outside Git worktrees")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path, help="Private JSON or versioned YAML input")
    parser.add_argument("output", type=Path, help="New private NVS binary or YAML backup")
    parser.add_argument("--idf-path", type=Path, default=os.environ.get("IDF_PATH"))
    parser.add_argument("--export-yaml", action="store_true")
    parser.add_argument("--include-secrets", action="store_true", help="Explicitly export passwords in YAML")
    args = parser.parse_args()
    try:
        src, dest = private_path(args.config), private_path(args.output)
        if dest.exists():
            raise ValueError("Output already exists")
        if args.include_secrets and not args.export_yaml:
            raise ValueError("Secret export requires YAML mode")
        config = load_config(src)
        if args.export_yaml:
            if dest.suffix.lower() not in (".yaml", ".yml"):
                raise ValueError("Backup output must use YAML extension")
            write_private(dest, export_yaml(config, args.include_secrets).encode("utf-8"))
            print("Private YAML backup generated (not flashed).")
            return
        if not args.idf_path:
            raise ValueError("ESP-IDF path required")
        generator = args.idf_path / "components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
        if not generator.is_file():
            raise ValueError("ESP-IDF NVS generator not found")
        # Temporary files remain in the private destination directory, never the repo.
        rows = config_rows(config)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            csv_path, bin_path = Path(tmp) / "input.csv", Path(tmp) / "comm.bin"
            with csv_path.open("w", encoding="utf-8", newline="") as stream:
                write_csv(stream, rows)
            invocation = [sys.executable, str(generator), "generate", str(csv_path),
                          str(bin_path), hex(PARTITION_SIZE)]
            result = subprocess.run(invocation, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if result.returncode or not bin_path.is_file() or bin_path.stat().st_size != PARTITION_SIZE:
                raise ValueError("ESP-IDF NVS image generation failed")
            write_private(dest, bin_path.read_bytes())
        print("Private comm_cfg NVS image generated (not flashed).")
    except (OSError, ValueError, UnicodeError):
        # Do not print JSON parsing errors, paths or subprocess output containing secrets.
        parser.exit(1, "Provisioning failed; check private paths, field schema and ESP-IDF installation.\n")


if __name__ == "__main__":
    main()
