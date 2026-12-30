"""Fail CI if the resolved ESP-IDF build silently omits a panel feature."""
import argparse
import json
from pathlib import Path
import shlex


# Check the actual sdkconfig independently of the defaults passed to CMake.
OPTIONS = {
    "HMI_COMM_ENABLE": "y",
    "HMI_ENABLE_WATER": "y",
    "HMI_ENERGY_ANIMATION_PERIOD_MS": "25",
    "HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT": "y",
    "MQTT_USE_CUSTOM_CONFIG": "y",
    "MQTT_POLL_READ_TIMEOUT_MS": "50",
    "MQTT_EVENT_QUEUE_SIZE": "6",
    "HMI_GATEWAY_VALVE": "y",
    "HMI_GATEWAY_VALVE_BASE": '"fixture/protected"',
    "HMI_GATEWAY_BROKER": '"mqtt://demo.invalid"',
    "HMI_PANEL_DEV_USER": '"demo"',
    "HMI_PANEL_DEV_REQUEST_ONLY": "y",
    "HMI_MAIN_VALVE_CONTROL": "y",
    "HMI_HA_REGENERATION": "y",
}

# CMake definitions are scoped to components. A match on an unrelated source
# does not establish that the consumer actually compiled the feature.
DEFINES = {
    "comm_mqtt_driver.c": {
        "HMI_CABINET_CONTROL=1", "HMI_CABINET_MQTT_COMMANDS=1",
        'HMI_CABINET_ROUTES_FILE="/ci-fixtures/routes.inc"', 'HMI_DISPLAY_AREA="ci_zone"',
    },
    "system_manager.c": {"HMI_CABINET_CONTROL=1"},
    "cabinet_overview.c": {'HMI_CABINET_FILE="/ci-fixtures/cabinet.inc"'},
    "water_overview.c": {
        'HMI_WATER_FIRST_STAMP="202601151200"', "HMI_WATER_FIRST_LITRES=0",
        "HMI_WATER_SETPOINT_BAR=2", 'HMI_WATER_FILTER_1="TestA"',
        'HMI_WATER_FILTER_2="TestB"', 'HMI_WATER_FILTER_3="TestC"',
    },
    "ha_action.c": set(),
}


def check_profile(config: str, commands: list[dict]) -> None:
    options = dict(line.split("=", 1) for line in config.splitlines() if line.startswith("CONFIG_"))
    for name, value in OPTIONS.items():
        if options.get("CONFIG_" + name) != value:
            raise ValueError(f"Incorrect or missing CONFIG_{name} in integration build")
    if options.get("CONFIG_HMI_LIVE_TELEMETRY_ONLY") == "y":
        raise ValueError("Unexpected telemetry-only policy in integration build")

    sources = {Path(c["file"]).name: c for c in commands}
    for source, expected in DEFINES.items():
        if source not in sources:
            raise ValueError(f"Missing integration source {source}")
        entry = sources[source]
        args = entry.get("arguments") or shlex.split(entry["command"])
        for define in sorted(expected):
            if "-D" + define not in args:
                raise ValueError(f"Incorrect or missing {define.split('=')[0]} for {source}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    fw = parser.parse_args().firmware
    try:
        check_profile((fw / "sdkconfig").read_text(encoding="utf-8"),
                      json.loads((fw / "build/compile_commands.json").read_bytes()))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print("Verified synthetic integration Kconfig and component compiler definitions.")
