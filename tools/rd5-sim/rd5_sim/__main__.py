# SPDX-License-Identifier: Apache-2.0
"""Run one or both simulated units.

python -m rd5_sim                       # both units: ecv280 on :5020, ecv380 on :5021
python -m rd5_sim --unit ecv380 --port 5021 --strict-timing
python -m rd5_sim --host 0.0.0.0        # expose on the LAN (e.g. for the real ESP32)
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import logging

from rd5_sim.model import Outdoor, Rd5Unit, SimClock
from rd5_sim.profiles import PROFILES
from rd5_sim.server import ExtraConnection, Rd5Server

log = logging.getLogger("rd5_sim")


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Atrea RD5 Modbus TCP simulator")
    p.add_argument(
        "--unit",
        choices=sorted(PROFILES),
        action="append",
        help="unit profile to run (repeatable; default: both)",
    )
    p.add_argument(
        "--host", default="127.0.0.1", help="bind address (default loopback; Modbus has no auth)"
    )
    p.add_argument("--port", type=int, default=5020, help="first port; further units use +1, +2")
    p.add_argument(
        "--strict-timing",
        action="store_true",
        help="answer exception 06 (busy) when batches are < 5 s apart",
    )
    p.add_argument("--min-batch-interval", type=float, default=5.0)
    p.add_argument("--read-only", action="store_true", help="reject every write (v0.x/v1.0 tests)")
    p.add_argument(
        "--disabled",
        action="store_true",
        help="simulate 3.15.1 Modbus TCP = NO (accept, then close)",
    )
    p.add_argument(
        "--extra-connection",
        choices=[e.value for e in ExtraConnection],
        default=ExtraConnection.REFUSE.value,
    )
    p.add_argument(
        "--time-scale",
        type=float,
        default=1.0,
        help="speed up the units' clock (schedules, temperatures)",
    )
    p.add_argument("--outdoor-mean", type=float, default=2.0, help="mean outdoor temperature")
    p.add_argument(
        "--alarm",
        type=int,
        action="append",
        default=[],
        help="raise discrete alarm, e.g. --alarm 11122 (clogged filter)",
    )
    p.add_argument(
        "--idle-timeout",
        type=float,
        default=300.0,
        help="drop a connection after this many silent seconds (frees half-open connections)",
    )
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--stats-interval", type=float, default=60.0)
    p.add_argument("-v", "--verbose", action="store_true")
    return p.parse_args(argv)


async def run(args: argparse.Namespace) -> None:
    clock = SimClock(args.time_scale)
    outdoor = Outdoor(mean_c=args.outdoor_mean, seed=args.seed)  # shared by both units
    servers: list[Rd5Server] = []
    for offset, key in enumerate(args.unit or ["ecv280", "ecv380"]):
        unit = Rd5Unit(
            PROFILES[key],
            clock,
            outdoor,
            min_batch_interval_s=args.min_batch_interval,
            strict_timing=args.strict_timing,
            read_only=args.read_only,
            seed=args.seed + offset,
        )
        unit.alarms.update(args.alarm)
        server = Rd5Server(
            unit,
            args.host,
            args.port + offset,
            enabled=not args.disabled,
            extra_connection=ExtraConnection(args.extra_connection),
            idle_timeout_s=args.idle_timeout,
        )
        await server.start()
        servers.append(server)
    try:
        while True:
            await asyncio.sleep(args.stats_interval)
            for s in servers:
                st = s.unit.stats
                log.info(
                    "%s: reads=%d writes ok/rejected=%d/%d spacing-violations=%d "
                    "connections ok/rejected=%d/%d",
                    s.unit.profile.key,
                    st.reads,
                    st.writes_accepted,
                    st.writes_rejected,
                    st.spacing_violations,
                    st.connections_accepted,
                    st.connections_rejected,
                )
    finally:
        for s in servers:
            await s.stop()


def main(argv: list[str] | None = None) -> None:
    args = parse_args(argv)
    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(levelname)s %(message)s",
    )
    with contextlib.suppress(KeyboardInterrupt):
        asyncio.run(run(args))


if __name__ == "__main__":
    main()
