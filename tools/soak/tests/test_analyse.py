# SPDX-License-Identifier: Apache-2.0
import pytest

from soak import analyse, read_password


def row(t, uptime, heap, online="1", age="5", error=""):
    return {
        "time": f"2027-01-01T{t}",
        "uptime_s": str(uptime),
        "free_heap": str(heap),
        "min_free_heap": str(heap - 20000),
        "u1_online": online,
        "u1_age_s": age,
        "u2_online": "1",
        "u2_age_s": age,
        "error": error,
    }


def test_stable_run():
    rows = [row(f"{10 + i // 60:02d}:{i % 60:02d}:00", 60 * i, 137000) for i in range(30)]
    r = analyse(rows)
    assert r.reboots == 0
    assert r.heap_slope_per_hour == pytest.approx(0.0)
    assert r.both_online_pct == 100.0
    assert r.min_free_heap == 117000


def test_detects_leak_and_reboot_and_errors():
    leaking = [row(f"10:{i:02d}:00", 60 * i, 137000 - 100 * i) for i in range(20)]
    assert analyse(leaking).heap_slope_per_hour == pytest.approx(-6000.0)
    rebooted = [*leaking, row("10:30:00", 10, 140000)]
    r = analyse(rebooted)
    assert r.reboots == 1
    assert r.heap_slope_per_hour is None  # trend is meaningless across a reboot
    r = analyse([*leaking, {**row("10:31:00", 0, 0), "error": "TimeoutError: x"}])
    assert r.errors == 1


def test_offline_unit_lowers_availability():
    rows = [row("10:00:00", 0, 1), row("10:01:00", 60, 1, online="0")]
    assert analyse(rows).both_online_pct == 50.0


def test_read_password_formats(tmp_path):
    cfg = tmp_path / "sdkconfig.local"
    cfg.write_text('CONFIG_X=1\nCONFIG_ATREA_ADMIN_PASSWORD="s3cret phrase!"\n')
    assert read_password(cfg) == "s3cret phrase!"
    plain = tmp_path / "pw.txt"
    plain.write_text("plain password\n")
    assert read_password(plain) == "plain password"
