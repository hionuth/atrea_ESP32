# SPDX-License-Identifier: Apache-2.0
"""Guard: the probe must never be able to write to a unit."""

import pathlib
import re

SOURCES = sorted((pathlib.Path(__file__).parent.parent / "rd5_probe").glob("*.py"))
WRITE_PATTERN = re.compile(r"\bwrite_(coil|coils|register|registers)\b|\bmask_write|readwrite")


def test_sources_exist():
    assert SOURCES


def test_no_write_calls():
    offenders = [p.name for p in SOURCES if WRITE_PATTERN.search(p.read_text())]
    assert offenders == [], f"write calls found in {offenders}"
