# SPDX-License-Identifier: Apache-2.0
"""Profiles for the two units of the house. Values marked (assumed) are placeholders
until the M1 probe reads the real configuration."""

from __future__ import annotations

from rd5_sim.model import (
    C_CIRC_VENT,
    C_VAV,
    H_BYPASS_FITTED,
    H_CIRCULATION_DAMPER,
    H_COOLER,
    H_FAN_CONTROL,
    H_FILTER_PERIOD_DAYS,
    H_HEATER,
    H_ORIENTATION,
    H_SEASON_SETTING,
    H_TEMP_CONTROL,
    SCHEDULE,
    SEASON_HEATING,
    SEASON_NON_HEATING,
    Profile,
    SwitchPoint,
)

VENTILATION = 2

_CONFIG = {
    H_ORIENTATION: 1,  # supply fan = M1 (assumed)
    H_HEATER: 0,  # no heater (assumed)
    H_COOLER: 0,
    H_FAN_CONTROL: 0,  # direct speed control, power 12-100 % (assumed; verify Q2)
    H_TEMP_CONTROL: 0,
    H_FILTER_PERIOD_DAYS: 180,
    H_SEASON_SETTING: 2,  # automatic by averaged outdoor temperature
    H_CIRCULATION_DAMPER: 0,  # ECV5 units have no circulation damper
    H_BYPASS_FITTED: 1,
}
_COILS = {C_VAV: False, C_CIRC_VENT: False}

# The units' own weekly programme (same every day in the simulator).
_HEATING = (
    SwitchPoint(0, 0, 30, VENTILATION, 240, 0),
    SwitchPoint(6, 0, 50, VENTILATION, 240, 0),
    SwitchPoint(8, 0, 35, VENTILATION, 240, 0),
    SwitchPoint(17, 0, 50, VENTILATION, 240, 0),
    SwitchPoint(22, 0, 30, VENTILATION, 240, 0),
)
_NON_HEATING = (
    SwitchPoint(0, 0, 60, VENTILATION, 220, 0),
    SwitchPoint(7, 0, 40, VENTILATION, 220, 0),
    SwitchPoint(21, 0, 60, VENTILATION, 220, 0),
)

PROFILES: dict[str, Profile] = {
    # Readings seeded from the 380 ECV5 web UI (docs/research/web-ui-observations.md):
    # on its weekly programme, 35 % daytime power, Ventilation, 24.0 degrees C requested, zone 1.
    "ecv380": Profile(
        key="ecv380",
        model="DUPLEX 380 ECV5.RD5",
        max_flow_m3h=365,
        flow_measurement=False,
        holding_config=dict(_CONFIG),
        coil_config=dict(_COILS),
        sources=(SCHEDULE, SCHEDULE, SCHEDULE, SCHEDULE),
        manual=(35, VENTILATION, 240, 0),
        schedules={SEASON_HEATING: _HEATING, SEASON_NON_HEATING: _NON_HEATING},
        indoor_c=21.0,
        filter_age_days=60,
    ),
    "ecv280": Profile(
        key="ecv280",
        model="DUPLEX 280 ECV5.RD5",
        max_flow_m3h=285,
        flow_measurement=False,
        holding_config=dict(_CONFIG),
        coil_config=dict(_COILS),
        sources=(SCHEDULE, SCHEDULE, SCHEDULE, SCHEDULE),
        manual=(35, VENTILATION, 240, 0),
        schedules={SEASON_HEATING: _HEATING, SEASON_NON_HEATING: _NON_HEATING},
        indoor_c=21.5,
        filter_age_days=175,  # reaches the 180-day filter warning soon, to exercise D11183
    ),
}
