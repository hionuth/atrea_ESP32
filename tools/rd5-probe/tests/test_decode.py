# SPDX-License-Identifier: Apache-2.0
import pytest

from rd5_probe import decode
from rd5_probe.__main__ import summarise


@pytest.mark.parametrize(
    ("raw", "expected"),
    [(0, 0.0), (225, 22.5), (1300, 130.0), (65535, -0.1), (65486, -5.0), (65036, -50.0)],
)
def test_temperature_in_range(raw, expected):
    assert decode.temperature(raw) == pytest.approx(expected)


@pytest.mark.parametrize("raw", [1301, 32767, 32768, 65035])
def test_temperature_out_of_range(raw):
    assert decode.temperature(raw) is None


def test_temperature_rejects_non_16_bit():
    with pytest.raises(ValueError, match="16-bit"):
        decode.temperature(70000)


def test_label_unknown_keeps_raw():
    assert decode.label(decode.MODES, 2) == "Ventilation (2)"
    assert decode.label(decode.MODES, 99) == "unknown (99)"


def test_summarise_matches_web_ui_reference():
    # Values from docs/research/web-ui-observations.md (380 ECV5): Program, 35 %, Ventilation.
    raw = {
        "control": [1, 1, 1, 1, 35, 2, 240, 0],
        "temperatures": [143, 204, 0, 0, 210],
        "alarms_a": [False] * 22 + [True] + [False] * 27,
        "alarms_b": [False] * 35,
    }
    out = summarise(raw)
    assert out["sources"]["power"] == "Schedule (1)"
    assert out["power_in_effect"] == 35
    assert out["mode_in_effect"] == "Ventilation (2)"
    assert out["temperatures_c"]["T-ODA"] == pytest.approx(14.3)
    assert out["active_alarms"] == ["D11122"]  # clogged filter
