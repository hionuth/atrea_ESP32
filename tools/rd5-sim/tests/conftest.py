# SPDX-License-Identifier: Apache-2.0
from __future__ import annotations

from datetime import datetime, timedelta

import pytest

from rd5_sim.model import Outdoor, Rd5Unit
from rd5_sim.profiles import PROFILES


class FakeClock:
    def __init__(self, wall: datetime) -> None:
        self._wall = wall
        self._mono = 1000.0

    def monotonic(self) -> float:
        return self._mono

    def wall(self) -> datetime:
        return self._wall

    def advance(self, seconds: float) -> None:
        self._mono += seconds
        self._wall += timedelta(seconds=seconds)


@pytest.fixture
def clock() -> FakeClock:
    return FakeClock(datetime(2027, 1, 4, 12, 0, 0))  # Monday noon, heating season


@pytest.fixture
def unit(clock: FakeClock) -> Rd5Unit:
    return Rd5Unit(PROFILES["ecv380"], clock, Outdoor(mean_c=2.0), min_batch_interval_s=5.0)
