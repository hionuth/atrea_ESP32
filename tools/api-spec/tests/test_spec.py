# SPDX-License-Identifier: Apache-2.0
"""docs/api/openapi.yaml must be valid and match the routes the firmware and the app use."""

import re
from pathlib import Path

import pytest
import yaml
from openapi_spec_validator import validate

ROOT = Path(__file__).resolve().parents[3]
SPEC = ROOT / "docs" / "api" / "openapi.yaml"
FIRMWARE = [
    ROOT / "firmware" / "components" / "webapi" / "src",  # the REST API
    ROOT / "firmware" / "components" / "platform" / "src",  # routes the server handles itself
]
WEB_CLIENT = ROOT / "web" / "src" / "api.ts"

# Literal "/api/..." strings in C++ that are prefixes for matching, not routes.
PREFIXES = {
    "/api/units/",
    "/api/jobs/",
    "/api/users/",
    "/api/setup/",
    "/api/tls/",
    "/api/diag/",
    "/api/*",
}  # "/api/*": server wildcard


@pytest.fixture(scope="module")
def spec() -> dict:
    return yaml.safe_load(SPEC.read_text(encoding="utf-8"))


def spec_patterns(spec: dict) -> list[re.Pattern[str]]:
    return [
        re.compile("^" + re.sub(r"\\{[^}]+\\}", "[^/]+", re.escape(path)) + "$")
        for path in spec["paths"]
    ]


def firmware_routes() -> set[str]:
    routes: set[str] = set()
    for source in (f for d in FIRMWARE for f in d.glob("*.cpp")):
        routes.update(re.findall(r'"(/api/[^"]*)"', source.read_text(encoding="utf-8")))
    return routes - PREFIXES


def client_routes() -> set[str]:
    text = WEB_CLIENT.read_text(encoding="utf-8")
    routes = set(re.findall(r'"(/api/[^"]*)"', text))
    # Template literals: a ${...} after "/" is a path segment (`/api/users/${name}` ->
    # /api/users/x); anywhere else it is an optional query string (`/api/ota${query}` -> /api/ota).
    for route in re.findall(r"`(/api/[^`]*)`", text):
        segment = re.sub(r"(?<=/)\$\{[^}]+\}", "x", route)
        routes.add(re.sub(r"\$\{[^}]+\}", "", segment))
    return routes


def test_spec_is_valid_openapi(spec: dict) -> None:
    validate(spec)


def test_every_firmware_route_is_documented(spec: dict) -> None:
    patterns = spec_patterns(spec)
    missing = sorted(r for r in firmware_routes() if not any(p.match(r) for p in patterns))
    assert not missing, f"routes in the firmware but not in openapi.yaml: {missing}"


def firmware_literals() -> set[str]:
    literals: set[str] = set()
    for source in (f for d in FIRMWARE for f in d.glob("*.cpp")):
        literals.update(re.findall(r'"([^"\\]*)"', source.read_text(encoding="utf-8")))
    return literals


def test_every_documented_path_exists_in_the_firmware(spec: dict) -> None:
    routes = firmware_routes()
    literals = firmware_literals()
    unknown = []
    for path in spec["paths"]:
        if "{" not in path:
            if path not in routes:
                unknown.append(path)
            continue
        # Templated: the firmware matches a prefix, then the segments after the placeholder
        # (e.g. /api/units/{id}/power -> "/api/units/" and "power").
        prefix, _, rest = path.partition("{")
        tail = rest.partition("}")[2].strip("/")
        prefix_known = prefix in literals or prefix in routes
        tail_known = not tail or tail in literals or f"/{tail}" in literals
        if not (prefix_known and tail_known):
            unknown.append(path)
    assert not unknown, f"paths in openapi.yaml the firmware doesn't serve: {sorted(unknown)}"


def test_the_app_only_calls_documented_routes(spec: dict) -> None:
    patterns = spec_patterns(spec)
    missing = sorted(r for r in client_routes() if not any(p.match(r) for p in patterns))
    assert not missing, f"routes the app calls that openapi.yaml lacks: {missing}"


def test_state_changing_operations_require_the_csrf_header(spec: dict) -> None:
    for path, item in spec["paths"].items():
        for method in ("post", "put", "delete"):
            if method in item:
                refs = [p.get("$ref", "") for p in item[method].get("parameters", [])]
                assert "#/components/parameters/Csrf" in refs, f"{method.upper()} {path}"
