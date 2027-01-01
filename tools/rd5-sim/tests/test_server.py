# SPDX-License-Identifier: Apache-2.0
import asyncio
import struct

import pytest

from rd5_sim.model import Rd5Unit
from rd5_sim.profiles import PROFILES
from rd5_sim.server import ExtraConnection, Rd5Server

READ_POWER = struct.pack(">HHHBBHH", 7, 0, 6, 1, 3, 10704, 1)


async def start(clock, **kwargs) -> Rd5Server:
    server = Rd5Server(Rd5Unit(PROFILES["ecv380"], clock), "127.0.0.1", 0, **kwargs)
    await server.start()
    return server


async def request(reader, writer, adu: bytes, timeout: float = 1.0) -> bytes:
    writer.write(adu)
    await writer.drain()
    return await asyncio.wait_for(reader.read(260), timeout)


@pytest.mark.asyncio
async def test_read_over_tcp(clock):
    server = await start(clock)
    reader, writer = await asyncio.open_connection("127.0.0.1", server.port)
    resp = await request(reader, writer, READ_POWER)
    assert resp == struct.pack(">HHHBBBH", 7, 0, 5, 1, 3, 2, 35)
    writer.close()
    await server.stop()


@pytest.mark.asyncio
async def test_second_connection_refused(clock):
    server = await start(clock)
    r1, w1 = await asyncio.open_connection("127.0.0.1", server.port)
    await request(r1, w1, READ_POWER)
    r2, w2 = await asyncio.open_connection("127.0.0.1", server.port)
    assert await asyncio.wait_for(r2.read(260), 1) == b""  # closed by the unit
    assert await request(r1, w1, READ_POWER)  # first client unaffected
    assert server.unit.stats.connections_rejected == 1
    w1.close()
    w2.close()
    await server.stop()


@pytest.mark.asyncio
async def test_second_connection_replaces_first(clock):
    server = await start(clock, extra_connection=ExtraConnection.REPLACE)
    r1, w1 = await asyncio.open_connection("127.0.0.1", server.port)
    await request(r1, w1, READ_POWER)
    r2, w2 = await asyncio.open_connection("127.0.0.1", server.port)
    assert await request(r2, w2, READ_POWER)
    assert await asyncio.wait_for(r1.read(260), 1) == b""
    w1.close()
    w2.close()
    await server.stop()


@pytest.mark.asyncio
async def test_disabled_accepts_then_closes(clock):
    server = await start(clock, enabled=False)
    reader, writer = await asyncio.open_connection("127.0.0.1", server.port)
    assert await asyncio.wait_for(reader.read(260), 1) == b""
    writer.close()
    await server.stop()


@pytest.mark.asyncio
async def test_unit_id_zero_gets_no_answer(clock):
    server = await start(clock)
    reader, writer = await asyncio.open_connection("127.0.0.1", server.port)
    broadcast = struct.pack(">HHHBBHH", 1, 0, 6, 0, 3, 10704, 1)
    with pytest.raises(TimeoutError):
        await request(reader, writer, broadcast, timeout=0.3)
    assert await request(reader, writer, READ_POWER)
    writer.close()
    await server.stop()


@pytest.mark.asyncio
async def test_invalid_protocol_id_closes_connection(clock):
    server = await start(clock)
    reader, writer = await asyncio.open_connection("127.0.0.1", server.port)
    bad = struct.pack(">HHHBBHH", 1, 9, 6, 1, 3, 10704, 1)
    assert await request(reader, writer, bad) == b""
    writer.close()
    await server.stop()
