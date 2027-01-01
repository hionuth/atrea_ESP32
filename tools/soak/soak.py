# SPDX-License-Identifier: Apache-2.0
"""Soak test monitor for the Atrea controller (delivery plan M2: 72 h without a reset).

Read-only: it signs in and reads /api/health and /api/units once per interval, writing one CSV
row per sample. `report` summarises a CSV: reboots, free-heap trend, availability.

    python3 soak.py run --host 192.0.2.20 --password-file ../../firmware/sdkconfig.local \\
        --out ~/atrea-soak/soak.csv
    python3 soak.py report ~/atrea-soak/soak.csv
"""

from __future__ import annotations

import argparse
import csv
import http.client
import itertools
import json
import re
import ssl
import sys
import time
from dataclasses import dataclass
from pathlib import Path

FIELDS = [
    "time",
    "uptime_s",
    "free_heap",
    "min_free_heap",
    "rssi",
    "time_synced",
    "u1_online",
    "u1_age_s",
    "u2_online",
    "u2_age_s",
    "error",
]


def read_password(path: Path) -> str:
    """Accepts a plain file with the password, or sdkconfig.local (CONFIG_ATREA_ADMIN_PASSWORD)."""
    text = path.read_text()
    m = re.search(r'^CONFIG_ATREA_ADMIN_PASSWORD="(.*)"$', text, re.MULTILINE)
    return m.group(1) if m else text.strip()


class Client:
    def __init__(self, host: str, username: str, password: str) -> None:
        self.host = host
        self.username = username
        self.password = password
        self.cookie = ""
        # The device certificate is self-signed; this tool only talks to one known device.
        self.ctx = ssl.create_default_context()
        self.ctx.check_hostname = False
        self.ctx.verify_mode = ssl.CERT_NONE

    def _request(self, method: str, path: str, body: dict | None = None) -> tuple[int, dict, bytes]:
        conn = http.client.HTTPSConnection(self.host, 443, context=self.ctx, timeout=30)
        headers = {"Host": "atrea.local", "X-Requested-With": "atrea-ui"}
        if self.cookie:
            headers["Cookie"] = self.cookie
        data = None
        if body is not None:
            headers["Content-Type"] = "application/json"
            data = json.dumps(body)
        try:
            conn.request(method, path, body=data, headers=headers)
            resp = conn.getresponse()
            return resp.status, dict(resp.getheaders()), resp.read()
        finally:
            conn.close()

    def login(self) -> None:
        status, headers, _ = self._request(
            "POST", "/api/auth/login", {"username": self.username, "password": self.password}
        )
        if status != 200:
            raise RuntimeError(f"login failed: HTTP {status}")
        self.cookie = headers.get("Set-Cookie", "").split(";")[0]

    def get(self, path: str) -> dict:
        status, _, body = self._request("GET", path)
        if status == 401:
            self.login()
            status, _, body = self._request("GET", path)
        if status != 200:
            raise RuntimeError(f"GET {path}: HTTP {status}")
        return json.loads(body)


def sample(client: Client) -> dict:
    row: dict = {"time": time.strftime("%Y-%m-%dT%H:%M:%S"), "error": ""}
    try:
        health = client.get("/api/health")
        units = client.get("/api/units")["units"]
        row.update(
            uptime_s=health["uptime_s"],
            free_heap=health["free_heap"],
            min_free_heap=health["min_free_heap"],
            rssi=health["rssi"],
            time_synced=int(health["time_synced"]),
        )
        for i, unit in enumerate(units[:2], start=1):
            row[f"u{i}_online"] = int(unit["online"])
            row[f"u{i}_age_s"] = "" if unit["age_s"] is None else unit["age_s"]
    except Exception as exc:  # noqa: BLE001 - every failure becomes a data point
        row["error"] = f"{type(exc).__name__}: {exc}"[:200]
    return row


def run(args: argparse.Namespace) -> int:
    out = Path(args.out).expanduser()
    out.parent.mkdir(parents=True, exist_ok=True)
    new = not out.exists()
    client = Client(args.host, args.username, read_password(Path(args.password_file).expanduser()))
    end = time.time() + args.hours * 3600
    with out.open("a", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=FIELDS)
        if new:
            writer.writeheader()
        while time.time() < end:
            started = time.time()
            writer.writerow(sample(client))
            f.flush()
            time.sleep(max(1.0, args.interval - (time.time() - started)))
    return 0


@dataclass
class Report:
    samples: int
    hours: float
    errors: int
    reboots: int
    min_free_heap: int | None
    heap_slope_per_hour: float | None
    both_online_pct: float
    max_age_s: int | None

    def lines(self) -> list[str]:
        slope = (
            "n/a" if self.heap_slope_per_hour is None else f"{self.heap_slope_per_hour:+.0f} B/h"
        )
        return [
            f"samples            {self.samples} over {self.hours:.1f} h",
            f"request errors     {self.errors}",
            f"reboots            {self.reboots}",
            f"lowest free heap   {self.min_free_heap} bytes",
            f"free heap trend    {slope}",
            f"both units online  {self.both_online_pct:.2f} % of samples",
            f"max data age       {self.max_age_s} s",
        ]


def analyse(rows: list[dict]) -> Report:
    ok = [r for r in rows if not r.get("error")]
    reboots = sum(1 for a, b in itertools.pairwise(ok) if int(b["uptime_s"]) < int(a["uptime_s"]))
    heaps = [(int(r["uptime_s"]), int(r["free_heap"])) for r in ok]
    slope = None
    if len(heaps) >= 10 and reboots == 0:
        n = len(heaps)
        mean_x = sum(x for x, _ in heaps) / n
        mean_y = sum(y for _, y in heaps) / n
        var = sum((x - mean_x) ** 2 for x, _ in heaps)
        if var > 0:
            slope = sum((x - mean_x) * (y - mean_y) for x, y in heaps) / var * 3600
    both = [r for r in ok if r.get("u1_online") == "1" and r.get("u2_online") == "1"]
    ages = [int(r[k]) for r in ok for k in ("u1_age_s", "u2_age_s") if r.get(k) not in (None, "")]
    span = 0.0
    if len(rows) >= 2:
        t0 = time.mktime(time.strptime(rows[0]["time"], "%Y-%m-%dT%H:%M:%S"))
        t1 = time.mktime(time.strptime(rows[-1]["time"], "%Y-%m-%dT%H:%M:%S"))
        span = (t1 - t0) / 3600
    return Report(
        samples=len(rows),
        hours=span,
        errors=len(rows) - len(ok),
        reboots=reboots,
        min_free_heap=min((int(r["min_free_heap"]) for r in ok), default=None),
        heap_slope_per_hour=slope,
        both_online_pct=100.0 * len(both) / len(ok) if ok else 0.0,
        max_age_s=max(ages, default=None),
    )


def report(args: argparse.Namespace) -> int:
    with Path(args.csv).expanduser().open() as f:
        rows = list(csv.DictReader(f))
    print("\n".join(analyse(rows).lines()))
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    r = sub.add_parser("run")
    r.add_argument("--host", required=True, help="device IP address")
    r.add_argument("--username", default="admin")
    r.add_argument("--password-file", required=True)
    r.add_argument("--out", required=True)
    r.add_argument("--interval", type=float, default=60.0)
    r.add_argument("--hours", type=float, default=72.0)
    r.set_defaults(func=run)
    rep = sub.add_parser("report")
    rep.add_argument("csv")
    rep.set_defaults(func=report)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
