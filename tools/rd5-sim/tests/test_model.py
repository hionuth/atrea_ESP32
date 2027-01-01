# SPDX-License-Identifier: Apache-2.0
import pytest

from rd5_sim.model import (
    D_FILTER_INTERVAL,
    H_SEASON_SETTING,
    MANUAL,
    SCHEDULE,
    TEMPORARY,
    Outdoor,
    Rd5Unit,
    encode_temperature,
)
from rd5_sim.profiles import PROFILES
from rd5_sim.protocol import ExceptionCode, ModbusError

HOUR = 3600


def control(unit):
    return unit.read_holding_registers(10700, 8)


def test_initial_state_matches_web_ui(unit):
    # 380 ECV5 screenshot: Program, 35 %, Ventilation, 24.0 degrees C, zone 1 (index 0)
    assert control(unit) == [SCHEDULE] * 4 + [35, 2, 240, 0]


def test_schedule_drives_values_over_time(unit, clock):
    clock.advance(5 * HOUR)  # 17:00 -> 50 %
    assert unit.read_holding_registers(10704, 1) == [50]


def test_write_on_schedule_needs_temporary(unit, clock):
    unit.write_register(10708, 60)
    assert unit.read_holding_registers(10704, 1) == [35]  # not in effect yet (Atrea rule)
    unit.write_register(10700, TEMPORARY)
    assert unit.read_holding_registers(10700, 1) == [TEMPORARY]
    assert unit.read_holding_registers(10704, 1) == [60]
    clock.advance(5 * HOUR)  # next switch point 17:00 ends the temporary change
    assert unit.read_holding_registers(10700, 1) == [SCHEDULE]
    assert unit.read_holding_registers(10704, 1) == [50]


def test_manual_keeps_value_and_ignores_schedule(unit, clock):
    unit.write_register(10700, MANUAL)
    assert unit.read_holding_registers(10704, 1) == [35]
    unit.write_register(10708, 70)
    clock.advance(6 * HOUR)
    assert unit.read_holding_registers(10704, 1) == [70]
    unit.write_register(10700, SCHEDULE)  # hand back to the weekly programme (18:00 -> 50 %)
    assert unit.read_holding_registers(10704, 1) == [50]


@pytest.mark.parametrize(("address", "value"), [(10708, 5), (10708, 101), (10710, 99), (10711, 3)])
def test_out_of_range_values_rejected(unit, address, value):
    with pytest.raises(ModbusError) as exc:
        unit.write_register(address, value)
    assert exc.value.code == ExceptionCode.ILLEGAL_DATA_VALUE
    assert unit.stats.writes_rejected == 1


def test_power_zero_means_off(unit):
    unit.write_register(10700, MANUAL)
    unit.write_register(10708, 0)
    assert unit.read_holding_registers(10200, 2) == [0, 0]


def test_mode_availability(unit, clock):
    unit.write_register(10701, MANUAL)
    for unavailable in (3, 4, 5):  # no circulation damper; night precooling needs non-heating
        with pytest.raises(ModbusError):
            unit.write_register(10709, unavailable)
    unit.holding[H_SEASON_SETTING] = 1  # non-heating season
    unit.write_register(10709, 5)
    assert unit.read_holding_registers(10705, 1) == [5]


def test_service_registers_are_never_writable(unit):
    with pytest.raises(ModbusError) as exc:
        unit.write_register(10510, 1)
    assert exc.value.code == ExceptionCode.ILLEGAL_DATA_ADDRESS
    assert unit.read_holding_registers(10510, 1) == [0]
    assert unit.stats.write_log[-1].accepted is False


@pytest.mark.parametrize("address", [10704, 10714])
def test_in_effect_and_requested_registers_not_writable(unit, address):
    with pytest.raises(ModbusError):
        unit.write_register(address, 50)


def test_multi_write_is_atomic(unit, clock):
    clock.advance(10)
    with pytest.raises(ModbusError):
        unit.write_registers(10700, [MANUAL, 9])  # second value invalid
    assert unit.read_holding_registers(10700, 1) == [SCHEDULE]


def test_read_only_mode_rejects_everything(clock):
    unit = Rd5Unit(PROFILES["ecv380"], clock, read_only=True)
    with pytest.raises(ModbusError):
        unit.write_register(10708, 50)
    with pytest.raises(ModbusError):
        unit.write_coil(10007, True)
    assert unit.stats.write_attempts == 2
    assert unit.stats.writes_accepted == 0


def test_batch_spacing_is_counted(unit, clock):
    unit.read_holding_registers(10700, 8)
    clock.advance(1)
    unit.read_input_registers(10211, 5)
    assert unit.stats.spacing_violations == 1
    unit.read_holding_registers(10704, 1)  # single register: exempt
    clock.advance(5)
    unit.read_input_registers(10211, 5)
    assert unit.stats.spacing_violations == 1


def test_strict_timing_answers_busy(clock):
    unit = Rd5Unit(PROFILES["ecv380"], clock, strict_timing=True)
    unit.read_holding_registers(10700, 8)
    clock.advance(2)
    with pytest.raises(ModbusError) as exc:
        unit.read_holding_registers(10700, 8)
    assert exc.value.code == ExceptionCode.SERVER_DEVICE_BUSY


def test_filter_interval_alarm_and_reset(clock):
    unit = Rd5Unit(PROFILES["ecv280"], clock)  # filter age 175 of 180 days
    assert not unit.read_discrete_inputs(D_FILTER_INTERVAL, 1)[0]
    clock.advance(6 * 24 * HOUR)
    assert unit.read_discrete_inputs(D_FILTER_INTERVAL, 1)[0]
    unit.write_coil(10007, True)
    assert not unit.read_discrete_inputs(D_FILTER_INTERVAL, 1)[0]


def test_alarm_reset_coil(unit):
    unit.alarms.add(11105)  # DP1 pressure gauge failure
    assert unit.read_discrete_inputs(11105, 1) == [True]
    unit.write_coil(10005, True)
    assert unit.read_discrete_inputs(11105, 1) == [False]


def test_unknown_coil_write_rejected(unit):
    with pytest.raises(ModbusError):
        unit.write_coil(10510, True)  # T-ODA source: service setting


def test_temperatures_are_plausible(unit):
    oda, sup, eta, eha, ida = (
        (v - 0x10000 if v > 0x7FFF else v) / 10 for v in unit.read_input_registers(10211, 5)
    )
    assert oda < sup < eta  # heat recovery warms the supply air
    assert oda < eha < eta
    assert ida == pytest.approx(21.0, abs=0.2)


def test_negative_temperature_encoding():
    assert encode_temperature(-5.0) == 65486
    assert encode_temperature(-80.0) == 65036  # clamped to the documented minimum


def test_amotion_addresses_are_illegal(unit):
    with pytest.raises(ModbusError) as exc:
        unit.read_input_registers(1001, 1)
    assert exc.value.code == ExceptionCode.ILLEGAL_DATA_ADDRESS


def test_unit_clock_registers(unit):
    assert unit.read_input_registers(4, 6) == [2027, 1, 4, 12, 0, 0]


def test_season_follows_outdoor_average(clock):
    warm = Rd5Unit(PROFILES["ecv380"], clock, Outdoor(mean_c=18.0))
    assert warm.read_input_registers(11401, 1) == [1]
