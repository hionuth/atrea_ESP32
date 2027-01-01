# SPDX-License-Identifier: Apache-2.0
"""Decoders for RD5 register values (see docs/04-modbus-interface.md)."""

from __future__ import annotations

CONTROL_SOURCES = {0: "Manual", 1: "Schedule", 2: "Temporary"}
MODES = {
    0: "Off",
    1: "Automatic",
    2: "Ventilation",
    3: "Circulation + ventilation",
    4: "Circulation",
    5: "Night precooling",
    6: "Disbalance",
    7: "Overpressure",
}
ZONES = {0: "Zone 1", 1: "Zone 2", 2: "Zones 1+2"}
SEASONS = {0: "Heating", 1: "Non-heating"}
FAN_CONTROL = {
    0: "Direct speed (power 12-100 %)",
    1: "Constant flow (1-100 % of flow)",
    2: "Constant pressure (0/1/2)",
    3: "External IN1/IN2 (read-only power)",
    4: "Constant flow R_5 (enumerated)",
}

MIN_TENTHS = -500
MAX_TENTHS = 1300


def temperature(raw: int) -> float | None:
    """RD5 temperature: 16-bit two's complement, x0.1 degrees C; None if out of range."""
    if not 0 <= raw <= 0xFFFF:
        raise ValueError(f"not a 16-bit register value: {raw}")
    value = raw - 0x10000 if raw > 0x7FFF else raw
    if value < MIN_TENTHS or value > MAX_TENTHS:
        return None
    return value / 10


def label(table: dict[int, str], raw: int) -> str:
    """Human-readable enum value, keeping the raw number for unknown codes."""
    return f"{table[raw]} ({raw})" if raw in table else f"unknown ({raw})"
