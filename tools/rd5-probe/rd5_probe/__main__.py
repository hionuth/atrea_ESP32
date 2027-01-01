# SPDX-License-Identifier: Apache-2.0
"""Probe an RD5 unit over Modbus TCP, READ-ONLY.

Usage: python -m rd5_probe <host> [--unit-id 1] [--spacing 6] [--json]

This tool only issues read requests (FC02, FC03, FC04). It deliberately has no
code path that writes to the unit. The test suite enforces this.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from collections.abc import Callable
from typing import Any

from pymodbus.client import ModbusTcpClient

from rd5_probe import decode

# (name, kind, start, count): kind H = holding (FC03), I = input (FC04), D = discrete (FC02)
BATCHES: list[tuple[str, str, int, int]] = [
    ("control", "H", 10700, 8),
    ("temperatures", "I", 10211, 5),
    ("fan_control_method", "H", 10510, 1),
    ("season", "I", 11401, 1),
    ("airflow", "I", 11600, 4),
    ("outputs", "H", 10200, 6),
    ("alarms_a", "D", 11100, 50),
    ("alarms_b", "D", 11150, 35),
]


def read_batch(client: ModbusTcpClient, kind: str, start: int, count: int, unit_id: int) -> Any:
    readers: dict[str, Callable[..., Any]] = {
        "H": client.read_holding_registers,
        "I": client.read_input_registers,
        "D": client.read_discrete_inputs,
    }
    response = readers[kind](start, count=count, device_id=unit_id)
    if response.isError():
        return {"error": str(response)}
    return list(response.bits[:count]) if kind == "D" else list(response.registers)


def summarise(raw: dict[str, Any]) -> dict[str, Any]:
    out: dict[str, Any] = {}
    control = raw.get("control")
    if isinstance(control, list) and len(control) == 8:
        out["sources"] = {
            name: decode.label(decode.CONTROL_SOURCES, control[i])
            for i, name in enumerate(["power", "mode", "temperature", "zone"])
        }
        out["power_in_effect"] = control[4]
        out["mode_in_effect"] = decode.label(decode.MODES, control[5])
        out["temperature_in_effect_c"] = control[6] / 10
        out["zone_in_effect"] = decode.label(decode.ZONES, control[7])
    temps = raw.get("temperatures")
    if isinstance(temps, list) and len(temps) == 5:
        names = ["T-ODA", "T-SUP", "T-ETA", "T-EHA", "T-IDA"]
        out["temperatures_c"] = dict(zip(names, map(decode.temperature, temps), strict=True))
    fan = raw.get("fan_control_method")
    if isinstance(fan, list) and fan:
        out["fan_control_method"] = decode.label(decode.FAN_CONTROL, fan[0])
    season = raw.get("season")
    if isinstance(season, list) and season:
        out["season"] = decode.label(decode.SEASONS, season[0])
    active = [
        f"D{start + i}"
        for name, start in (("alarms_a", 11100), ("alarms_b", 11150))
        if isinstance(raw.get(name), list)
        for i, bit in enumerate(raw[name])
        if bit
    ]
    out["active_alarms"] = active
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Read-only Atrea RD5 Modbus probe")
    parser.add_argument("host")
    parser.add_argument("--port", type=int, default=502)
    parser.add_argument("--unit-id", type=int, default=1)
    parser.add_argument("--spacing", type=float, default=6.0, help="seconds between batches (>=5)")
    parser.add_argument("--json", action="store_true", help="print raw and decoded values as JSON")
    args = parser.parse_args(argv)
    if args.spacing < 5:
        parser.error("RD5 requires at least 5 s between multi-register batches")

    client = ModbusTcpClient(args.host, port=args.port, timeout=3)
    if not client.connect():
        print("Could not connect. Is 3.15.1 Modbus TCP = YES?", file=sys.stderr)
        return 2
    raw: dict[str, Any] = {}
    try:
        for i, (name, kind, start, count) in enumerate(BATCHES):
            if i:
                time.sleep(args.spacing)
            raw[name] = read_batch(client, kind, start, count, args.unit_id)
            print(f"read {name:<20} {kind}{start} x{count}", file=sys.stderr)
    finally:
        client.close()

    result = {"raw": raw, "decoded": summarise(raw)}
    print(json.dumps(result if args.json else result["decoded"], indent=2))
    errors = [name for name, value in raw.items() if isinstance(value, dict)]
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
