# SPDX-License-Identifier: Apache-2.0
"""asyncio Modbus TCP server wrapping one simulated unit."""

from __future__ import annotations

import asyncio
import contextlib
import logging
from enum import Enum

from rd5_sim.model import Rd5Unit
from rd5_sim.protocol import MBAP_HEADER_LEN, FramingError, build_adu, handle_pdu, parse_mbap

log = logging.getLogger("rd5_sim")


class ExtraConnection(Enum):
    REFUSE = "refuse"  # close the new connection (simulator default; real behaviour: Q3)
    REPLACE = "replace"  # close the old connection, keep the new one


class Rd5Server:
    def __init__(
        self,
        unit: Rd5Unit,
        host: str,
        port: int,
        *,
        enabled: bool = True,
        max_connections: int = 1,
        extra_connection: ExtraConnection = ExtraConnection.REFUSE,
        idle_timeout_s: float = 300.0,
    ) -> None:
        self.unit = unit
        self.host = host
        self.port = port
        self.enabled = enabled
        self.max_connections = max_connections
        self.extra_connection = extra_connection
        self.idle_timeout_s = idle_timeout_s
        self._active: list[asyncio.StreamWriter] = []
        self._server: asyncio.Server | None = None

    async def start(self) -> None:
        self._server = await asyncio.start_server(self._handle, self.host, self.port)
        sockets = self._server.sockets or []
        if sockets:
            self.port = sockets[0].getsockname()[1]  # resolves port 0 in tests
        log.info(
            "%s (%s) listening on %s:%d%s",
            self.unit.profile.key,
            self.unit.profile.model,
            self.host,
            self.port,
            "" if self.enabled else " [Modbus TCP disabled: accept-then-close]",
        )

    async def stop(self) -> None:
        for writer in list(self._active):
            writer.close()
        if self._server:
            self._server.close()
            await self._server.wait_closed()

    async def _handle(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        peer = writer.get_extra_info("peername")
        stats = self.unit.stats
        if not self.enabled:
            # Observed on the real units with 3.15.1 = NO: TCP accepted, then closed at once.
            stats.connections_rejected += 1
            await self._close(writer)
            return
        if len(self._active) >= self.max_connections:
            if self.extra_connection is ExtraConnection.REFUSE:
                stats.connections_rejected += 1
                log.warning("%s: refused extra connection from %s", self.unit.profile.key, peer)
                await self._close(writer)
                return
            old = self._active.pop(0)
            log.warning(
                "%s: new connection from %s replaces an old one", self.unit.profile.key, peer
            )
            old.close()
        stats.connections_accepted += 1
        self._active.append(writer)
        log.info("%s: client connected %s", self.unit.profile.key, peer)
        try:
            while True:
                header = await asyncio.wait_for(
                    reader.readexactly(MBAP_HEADER_LEN), timeout=self.idle_timeout_s
                )
                transaction_id, unit_id, pdu_length = parse_mbap(header)
                pdu = await reader.readexactly(pdu_length)
                if unit_id == 0:
                    continue  # RD5 answers any unit id except 0
                writer.write(build_adu(transaction_id, unit_id, handle_pdu(self.unit, pdu)))
                await writer.drain()
        except (asyncio.IncompleteReadError, ConnectionError, TimeoutError):
            pass
        except FramingError as error:
            log.warning("%s: closing connection from %s: %s", self.unit.profile.key, peer, error)
        finally:
            if writer in self._active:
                self._active.remove(writer)
            await self._close(writer)
            log.info("%s: client disconnected %s", self.unit.profile.key, peer)

    @staticmethod
    async def _close(writer: asyncio.StreamWriter) -> None:
        writer.close()
        with contextlib.suppress(ConnectionError):
            await writer.wait_closed()
