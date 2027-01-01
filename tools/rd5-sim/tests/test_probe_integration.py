# SPDX-License-Identifier: Apache-2.0
"""End-to-end: the read-only probe (pymodbus client) against the simulator."""

import asyncio
import pathlib
import sys
import threading

import pytest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "rd5-probe"))

from pymodbus.client import ModbusTcpClient

from rd5_probe.__main__ import BATCHES, read_batch, summarise
from rd5_sim.model import Rd5Unit
from rd5_sim.profiles import PROFILES
from rd5_sim.server import Rd5Server


@pytest.fixture
def running_sim(clock):
    unit = Rd5Unit(PROFILES["ecv380"], clock, min_batch_interval_s=0)
    unit.alarms.add(11122)  # clogged filter
    server = Rd5Server(unit, "127.0.0.1", 0)
    loop = asyncio.new_event_loop()
    ready = threading.Event()

    def serve():
        asyncio.set_event_loop(loop)
        loop.run_until_complete(server.start())
        ready.set()
        loop.run_forever()

    thread = threading.Thread(target=serve, daemon=True)
    thread.start()
    ready.wait(5)
    yield server
    asyncio.run_coroutine_threadsafe(server.stop(), loop).result(5)
    loop.call_soon_threadsafe(loop.stop)
    thread.join(5)


def test_probe_reads_simulated_unit(running_sim):
    client = ModbusTcpClient("127.0.0.1", port=running_sim.port, timeout=3)
    assert client.connect()
    raw = {name: read_batch(client, kind, start, count, 1) for name, kind, start, count in BATCHES}
    client.close()
    decoded = summarise(raw)
    assert decoded["sources"]["power"] == "Schedule (1)"
    assert decoded["power_in_effect"] == 35
    assert decoded["mode_in_effect"] == "Ventilation (2)"
    assert decoded["temperature_in_effect_c"] == 24.0
    assert decoded["fan_control_method"].startswith("Direct speed")
    assert decoded["season"] == "Heating (0)"
    assert decoded["active_alarms"] == ["D11122"]
    assert running_sim.unit.stats.write_attempts == 0  # the probe never writes
