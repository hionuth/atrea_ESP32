# SPDX-License-Identifier: Apache-2.0
"""Behavioural model of one RD5 unit (register map in docs/04-modbus-interface.md)."""

from __future__ import annotations

import logging
import math
import random
import time
from dataclasses import dataclass, field
from datetime import datetime, timedelta
from typing import Protocol

from rd5_sim.protocol import ExceptionCode, ModbusError

log = logging.getLogger("rd5_sim")

# Readable address ranges (assumption: real unit's behaviour outside documented
# registers is unknown; the simulator answers 0 inside these blocks, exception 02 outside).
COIL_RANGE = range(10000, 11000)
DISCRETE_RANGE = range(10000, 12000)
INPUT_RANGES = (range(0, 16), range(10000, 13000))
HOLDING_RANGE = range(10000, 13000)

# Control registers (Atrea "normal control")
SOURCE_BASE = 10700  # H10700..H10703: control source for power, mode, temperature, zone
EFFECTIVE_BASE = 10704  # H10704..H10707: values in effect
REQUEST_BASE = 10708  # H10708..H10711: write requests
REQUESTED_BASE = 10714  # H10714..H10717: requested now (read-only in practice)
PARAMS = ("power", "mode", "temperature", "zone")
MANUAL, SCHEDULE, TEMPORARY = 0, 1, 2

COIL_RESET_ALARMS = 10005
COIL_RESET_FILTER = 10007

WRITABLE_HOLDING = frozenset(range(SOURCE_BASE, SOURCE_BASE + 4)) | frozenset(
    range(REQUEST_BASE, REQUEST_BASE + 4)
)
WRITABLE_COILS = frozenset({COIL_RESET_ALARMS, COIL_RESET_FILTER})

# Configuration registers (read-only for clients)
H_ORIENTATION = 10501
H_HEATER = 10503
H_COOLER = 10507
H_FAN_CONTROL = 10510
H_TEMP_CONTROL = 10515
H_FILTER_PERIOD_DAYS = 10910
H_SEASON_SETTING = 11401
H_CIRCULATION_DAMPER = 11700
H_BYPASS_FITTED = 11800
C_VAV = 10508
C_CIRC_VENT = 10509

ALARM_FIRST = 11100
ALARM_LAST = 11184
D_FILTER_INTERVAL = 11183

SEASON_HEATING, SEASON_NON_HEATING = 0, 1
AUTO_SEASON_THRESHOLD_C = 13.0  # assumption for seasons 2/3 ("automatic"), not documented


class Clock(Protocol):
    def monotonic(self) -> float: ...
    def wall(self) -> datetime: ...


class SimClock:
    """Real monotonic time for protocol timing; optionally accelerated wall time for behaviour."""

    def __init__(self, time_scale: float = 1.0, start: datetime | None = None) -> None:
        self._scale = time_scale
        self._start_wall = start or datetime.now()
        self._start_mono = time.monotonic()

    def monotonic(self) -> float:
        return time.monotonic()

    def wall(self) -> datetime:
        if self._scale == 1.0:
            # Real time: follow the computer's clock. The monotonic clock stops while the
            # computer sleeps, which made the simulated units' clocks fall behind (found by the
            # controller's clock-drift check, M5).
            return datetime.now()
        elapsed = (time.monotonic() - self._start_mono) * self._scale
        return self._start_wall + timedelta(seconds=elapsed)


@dataclass(frozen=True)
class SwitchPoint:
    hour: int
    minute: int
    power: int
    mode: int
    temperature: int  # tenths of a degree C
    zone: int

    @property
    def minutes(self) -> int:
        return self.hour * 60 + self.minute


@dataclass
class Outdoor:
    """Outdoor climate; one instance is shared by both units of a house."""

    mean_c: float = 2.0
    amplitude_c: float = 4.0
    seed: int = 1
    _rng: random.Random = field(init=False, repr=False)

    def __post_init__(self) -> None:
        self._rng = random.Random(self.seed)  # noqa: S311 - simulation noise, not crypto

    def temperature(self, when: datetime) -> float:
        hours = when.hour + when.minute / 60
        daily = self.amplitude_c * math.sin(2 * math.pi * (hours - 9) / 24)  # peak at 15:00
        return self.mean_c + daily + self._rng.uniform(-0.1, 0.1)


@dataclass
class Profile:
    key: str
    model: str
    max_flow_m3h: int
    flow_measurement: bool
    holding_config: dict[int, int]
    coil_config: dict[int, bool]
    sources: tuple[int, int, int, int]
    manual: tuple[int, int, int, int]  # power, mode, temperature (tenths), zone
    schedules: dict[int, tuple[SwitchPoint, ...]]  # per season
    indoor_c: float = 21.0
    filter_age_days: int = 60
    active_alarms: tuple[int, ...] = ()


@dataclass
class WriteEvent:
    at: datetime
    table: str
    address: int
    value: int
    accepted: bool
    reason: str = ""


@dataclass
class Stats:
    reads: int = 0
    writes_accepted: int = 0
    writes_rejected: int = 0
    spacing_violations: int = 0
    connections_accepted: int = 0
    connections_rejected: int = 0
    write_log: list[WriteEvent] = field(default_factory=list)

    @property
    def write_attempts(self) -> int:
        return self.writes_accepted + self.writes_rejected


def encode_temperature(celsius: float) -> int:
    tenths = round(celsius * 10)
    tenths = max(-500, min(1300, tenths))
    return tenths & 0xFFFF


class Rd5Unit:
    """One simulated RD5 unit. Thread-unsafe by design: the server runs one event loop."""

    def __init__(
        self,
        profile: Profile,
        clock: Clock,
        outdoor: Outdoor | None = None,
        *,
        min_batch_interval_s: float = 5.0,
        strict_timing: bool = False,
        read_only: bool = False,
        seed: int = 1,
    ) -> None:
        self.profile = profile
        self.clock = clock
        self.outdoor = outdoor or Outdoor(seed=seed)
        self.min_batch_interval_s = min_batch_interval_s
        self.strict_timing = strict_timing
        self.read_only = read_only
        self.stats = Stats()
        self.holding: dict[int, int] = dict(profile.holding_config)
        self.coils: dict[int, bool] = dict(profile.coil_config)
        self.sources = list(profile.sources)
        self.manual = list(profile.manual)
        self.effective = list(profile.manual)
        self.temporary_until: list[datetime | None] = [None] * 4
        self.alarms: set[int] = set(profile.active_alarms)
        self.filter_reset_at = clock.wall() - timedelta(days=profile.filter_age_days)
        self.temperature_override: dict[str, float] = {}
        self._rng = random.Random(seed)  # noqa: S311 - simulation noise, not crypto
        self._last_batch: float | None = None
        self._refresh()

    # ----- protocol etiquette ------------------------------------------------------------

    def _check_batch(self, count: int) -> None:
        """RD5: keep >= 5 s between multi-index batches (single-index requests are exempt here)."""
        if count <= 1:
            return
        now = self.clock.monotonic()
        last, self._last_batch = self._last_batch, now
        if last is not None and now - last < self.min_batch_interval_s:
            self.stats.spacing_violations += 1
            log.warning(
                "%s: batch %.2f s after the previous one (< %.1f s)",
                self.profile.key,
                now - last,
                self.min_batch_interval_s,
            )
            if self.strict_timing:
                raise ModbusError(ExceptionCode.SERVER_DEVICE_BUSY, "batch spacing violated")

    # ----- schedule and control ----------------------------------------------------------

    def season(self) -> int:
        setting = self.holding.get(H_SEASON_SETTING, 2)
        if setting in (SEASON_HEATING, SEASON_NON_HEATING):
            return setting
        if self.outdoor.mean_c < AUTO_SEASON_THRESHOLD_C:
            return SEASON_HEATING
        return SEASON_NON_HEATING

    def _schedule_points(self) -> tuple[SwitchPoint, ...]:
        return self.profile.schedules[self.season()]

    def schedule_values(self, when: datetime) -> tuple[int, int, int, int]:
        points = self._schedule_points()
        minutes = when.hour * 60 + when.minute
        current = points[-1]  # wraps from the previous day
        for point in points:
            if point.minutes <= minutes:
                current = point
        return current.power, current.mode, current.temperature, current.zone

    def next_switch(self, when: datetime) -> datetime:
        minutes = when.hour * 60 + when.minute
        day = when.replace(hour=0, minute=0, second=0, microsecond=0)
        for point in self._schedule_points():
            if point.minutes > minutes:
                return day + timedelta(minutes=point.minutes)
        return day + timedelta(days=1, minutes=self._schedule_points()[0].minutes)

    def _refresh(self) -> None:
        now = self.clock.wall()
        scheduled = self.schedule_values(now)
        for i in range(4):
            until = self.temporary_until[i]
            if self.sources[i] == TEMPORARY and until is not None and now >= until:
                log.info("%s: temporary %s ended, back to schedule", self.profile.key, PARAMS[i])
                self.sources[i] = SCHEDULE
                self.temporary_until[i] = None
            if self.sources[i] == SCHEDULE:
                self.effective[i] = scheduled[i]
        period = self.holding.get(H_FILTER_PERIOD_DAYS, 0)
        age = (now - self.filter_reset_at).days
        if period and age >= period:
            self.alarms.add(D_FILTER_INTERVAL)
        else:
            self.alarms.discard(D_FILTER_INTERVAL)

    def _validate(self, index: int, value: int) -> None:
        def bad(reason: str) -> ModbusError:
            return ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, reason)

        if index == 0:  # power, depends on the fan control method
            method = self.holding.get(H_FAN_CONTROL, 0)
            allowed = {
                0: value == 0 or 12 <= value <= 100,
                1: 0 <= value <= 100,
                2: value in (0, 1, 2),
                3: False,
                4: value in {0, 10, 11, 12, 20, 21, 22, *range(30, 39)},
            }.get(method, False)
            if not allowed:
                raise bad(f"power {value} not allowed for fan control method {method}")
        elif index == 1:  # mode availability table
            vav = self.coils.get(C_VAV, False)
            available = {
                0: True,
                1: not vav,
                2: True,
                3: not vav and self.coils.get(C_CIRC_VENT, False),
                4: not vav and self.holding.get(H_CIRCULATION_DAMPER, 0) == 1,
                5: self.season() == SEASON_NON_HEATING,
                6: not vav,
                7: not vav,
            }.get(value, False)
            if not available:
                raise bad(f"mode {value} not available in this configuration")
        elif index == 2 and not 100 <= value <= 400:
            raise bad(f"temperature {value} outside 100..400")
        elif index == 3 and value not in (0, 1, 2):
            raise bad(f"zone {value} outside 0..2")

    def _apply_holding(self, address: int, value: int) -> None:
        now = self.clock.wall()
        if SOURCE_BASE <= address < SOURCE_BASE + 4:
            i = address - SOURCE_BASE
            if value not in (MANUAL, SCHEDULE, TEMPORARY):
                raise ModbusError(ExceptionCode.ILLEGAL_DATA_VALUE, f"source {value} outside 0..2")
            self.sources[i] = value
            if value == MANUAL:
                self.manual[i] = self.effective[i]  # keep what is in effect
                self.temporary_until[i] = None
            elif value == SCHEDULE:
                self.temporary_until[i] = None
            else:  # TEMPORARY: the last written request takes effect until the next switch point
                self.effective[i] = self.manual[i]
                self.temporary_until[i] = self.next_switch(now)
        else:
            i = address - REQUEST_BASE
            self._validate(i, value)
            self.manual[i] = value
            if self.sources[i] in (MANUAL, TEMPORARY):
                self.effective[i] = value
            # On SCHEDULE the value waits until the client writes 2 (Temporary) to the source.
        self._refresh()

    def _reject(
        self,
        table: str,
        address: int,
        value: int,
        reason: str,
        code: ExceptionCode = ExceptionCode.ILLEGAL_DATA_ADDRESS,
    ) -> ModbusError:
        self.stats.writes_rejected += 1
        self.stats.write_log.append(
            WriteEvent(self.clock.wall(), table, address, value, False, reason)
        )
        log.warning(
            "%s: REJECTED write %s%d=%d (%s)", self.profile.key, table, address, value, reason
        )
        return ModbusError(code, reason)

    def _accept(self, table: str, address: int, value: int) -> None:
        self.stats.writes_accepted += 1
        self.stats.write_log.append(WriteEvent(self.clock.wall(), table, address, value, True))
        log.info("%s: write %s%d=%d", self.profile.key, table, address, value)

    # ----- Device interface (called by protocol.handle_pdu) -----------------------------

    def read_coils(self, address: int, count: int) -> list[bool]:
        self._check_read(COIL_RANGE, address, count)
        return [self.coils.get(a, False) for a in range(address, address + count)]

    def read_discrete_inputs(self, address: int, count: int) -> list[bool]:
        self._check_read(DISCRETE_RANGE, address, count)
        return [a in self.alarms for a in range(address, address + count)]

    def read_holding_registers(self, address: int, count: int) -> list[int]:
        self._check_read(HOLDING_RANGE, address, count)
        return [self._holding_value(a) for a in range(address, address + count)]

    def read_input_registers(self, address: int, count: int) -> list[int]:
        if not any(address in r and address + count - 1 in r for r in INPUT_RANGES):
            raise ModbusError(ExceptionCode.ILLEGAL_DATA_ADDRESS, f"I{address} x{count}")
        self._check_batch(count)
        self.stats.reads += 1
        self._refresh()
        temps = self.temperatures()
        return [self._input_value(a, temps) for a in range(address, address + count)]

    def write_register(self, address: int, value: int) -> None:
        self._write_holding(address, [value])

    def write_registers(self, address: int, values: list[int]) -> None:
        self._write_holding(address, values)

    def write_coil(self, address: int, value: bool) -> None:
        if self.read_only:
            raise self._reject("C", address, int(value), "simulator is read-only")
        if address not in WRITABLE_COILS:
            raise self._reject("C", address, int(value), "coil not in the write allow-list")
        if value:
            if address == COIL_RESET_FILTER:
                self.filter_reset_at = self.clock.wall()
            else:
                self.alarms -= {a for a in self.alarms if a != D_FILTER_INTERVAL}
        self._accept("C", address, int(value))
        self._refresh()

    # ----- helpers -----------------------------------------------------------------------

    def _check_read(self, valid: range, address: int, count: int) -> None:
        if address not in valid or address + count - 1 not in valid:
            raise ModbusError(ExceptionCode.ILLEGAL_DATA_ADDRESS, f"{address} x{count}")
        self._check_batch(count)
        self.stats.reads += 1
        self._refresh()

    def _write_holding(self, address: int, values: list[int]) -> None:
        self._check_batch(len(values))
        addresses = range(address, address + len(values))
        for a, v in zip(addresses, values, strict=True):
            if self.read_only:
                raise self._reject("H", a, v, "simulator is read-only")
            if a not in WRITABLE_HOLDING:
                raise self._reject("H", a, v, "register not in the write allow-list")
        snapshot = (
            list(self.sources),
            list(self.manual),
            list(self.effective),
            list(self.temporary_until),
        )
        try:
            for a, v in zip(addresses, values, strict=True):
                self._apply_holding(a, v)
        except ModbusError as error:
            self.sources, self.manual, self.effective, self.temporary_until = snapshot
            raise self._reject("H", address, values[0], error.reason, error.code) from None
        for a, v in zip(addresses, values, strict=True):
            self._accept("H", a, v)

    def running(self) -> bool:
        return self.effective[0] > 0 and self.effective[1] != 0

    def temperatures(self) -> dict[str, float]:
        now = self.clock.wall()
        oda = self.outdoor.temperature(now)
        ida = self.profile.indoor_c + self._rng.uniform(-0.1, 0.1)
        eta = ida + 0.3
        bypass = self.season() == SEASON_NON_HEATING and ida * 10 > self.effective[2] and oda < ida
        efficiency = 0.9 if self.running() and not bypass else 0.0
        temps = {
            "T-ODA": oda,
            "T-SUP": oda + efficiency * (eta - oda) if self.running() else ida,
            "T-ETA": eta,
            "T-EHA": eta - efficiency * (eta - oda) if self.running() else ida,
            "T-IDA": ida,
        }
        temps.update(self.temperature_override)
        return temps

    def _holding_value(self, address: int) -> int:
        if SOURCE_BASE <= address < SOURCE_BASE + 4:
            return self.sources[address - SOURCE_BASE]
        if EFFECTIVE_BASE <= address < EFFECTIVE_BASE + 4:
            return self.effective[address - EFFECTIVE_BASE]
        if REQUEST_BASE <= address < REQUEST_BASE + 4:
            return self.manual[address - REQUEST_BASE]
        if REQUESTED_BASE <= address < REQUESTED_BASE + 4:
            return self.effective[address - REQUESTED_BASE]
        if address in (10200, 10201):  # fan control voltages, synthetic: 2 V + 0.08 V per %
            return 2000 + 80 * self.effective[0] if self.running() else 0
        return self.holding.get(address, 0)

    def _input_value(self, address: int, temps: dict[str, float]) -> int:
        now = self.clock.wall()
        clock = {4: now.year, 5: now.month, 6: now.day, 7: now.hour, 8: now.minute, 9: now.second}
        if address in clock:
            return clock[address]
        names = {10211: "T-ODA", 10212: "T-SUP", 10213: "T-ETA", 10214: "T-EHA", 10215: "T-IDA"}
        if address in names:
            return encode_temperature(temps[names[address]])
        if address == 11401:
            return self.season()
        if address == 11420:
            return encode_temperature(self.outdoor.mean_c)
        if 11600 <= address <= 11603 and self.profile.flow_measurement and self.running():
            flow = round(self.profile.max_flow_m3h * self.effective[0] / 100)
            return flow if address in (11600, 11601) else max(0, flow + self._rng.randint(-3, 3))
        return 0
