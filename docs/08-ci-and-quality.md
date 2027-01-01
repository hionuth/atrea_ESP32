# 08 — CI, quality and security checks

CI runs on **GitHub Actions** ([ADR-0007](adr/0007-github-actions-ci.md)). Every pull request to
`main` must pass all required checks. `main` is protected.

## Pipeline overview

```mermaid
flowchart LR
    pr[PR / push] --> lint & build & test & sec
    subgraph lint[Lint and format]
        cf[clang-format check]
        ct[clang-tidy]
        cpc[cppcheck]
        esl[eslint + tsc]
        ruff[ruff — Python tools]
        al[actionlint + zizmor]
    end
    subgraph build[Build]
        fw[Firmware — espressif/idf container<br/>size report + budget]
        web[Web — Vite build<br/>bundle size budget]
    end
    subgraph test[Test]
        host[Host unit tests<br/>GoogleTest + ASan/UBSan<br/>coverage]
        wt[Web unit tests — Vitest]
        it[Integration: core client ↔ RD5 simulator]
    end
    subgraph sec[Security]
        cq[CodeQL<br/>c-cpp, js/ts, python, actions]
        sg[Semgrep]
        gl[gitleaks]
        osv[OSV-Scanner]
        sbom[esp-idf-sbom check]
        dr[Dependency review]
    end
```

## Workflows

| File | Trigger | Jobs |
|------|---------|------|
| `.github/workflows/ci.yml` | PR, push to `main` | lint, firmware build, web build, host tests, web tests, integration tests |
| `.github/workflows/codeql.yml` | PR, push, weekly | CodeQL analysis: `c-cpp` (manual build of the portable core and host tests; firmware platform code added from M2), `javascript-typescript`, `python`, `actions` |
| `.github/workflows/security.yml` | PR, push, nightly | Semgrep, gitleaks, OSV-Scanner, npm audit, esp-idf-sbom vulnerability check, dependency review (PR only) |
| `.github/workflows/fuzz.yml` *(from M2)* | nightly, manual | libFuzzer targets (Modbus parser, JSON parser), 10 min each, crash artefacts kept |
| `.github/workflows/release.yml` *(from M3)* | tag `v*` | Build release firmware (unsigned) and web bundle, SBOM (SPDX + CycloneDX), checksums, draft GitHub release |
| `.github/workflows/scorecard.yml` | weekly | OpenSSF Scorecard (meaningful for a public repo) |
| `.github/dependabot.yml` | weekly | Version updates for `github-actions`, `npm` (web), `pip` (tools), with a 7-day cooldown so brand-new releases aren't adopted immediately |

## Check details

| Area | Tool | Fails the build on |
|------|------|--------------------|
| C++ format | clang-format (repo `.clang-format`) | any diff |
| C++ static analysis | clang-tidy (`bugprone-*`, `cert-*`, `cppcoreguidelines-*` subset, `performance-*`, `readability-*` subset), run on the host build's compile database (portable core and transport). ESP32 platform code is covered by the firmware CodeQL job and cppcheck instead | any warning in project code |
| C/C++ static analysis | cppcheck with `--enable=warning,style,performance,portability` and the MISRA addon in report-only mode | warning and error severities |
| SAST | CodeQL `security-extended` query suite | any alert of severity ≥ medium |
| SAST | Semgrep rulesets `p/c`, `p/cpp`, `p/javascript`, `p/typescript`, `p/python`, `p/github-actions`, plus project rules (e.g. "no writes outside WritePolicy") | any ERROR finding |
| Secrets | gitleaks (full history on push, diff on PR) | any finding |
| Dependencies | OSV-Scanner on `web/package-lock.json`, `tools/**/requirements*.txt`, and the ESP-IDF component lock file | known vulnerability, unless listed with a justification in `osv-scanner.toml` |
| Dependencies | `npm audit --audit-level=high` | high or critical |
| Firmware SBOM | Espressif `esp-idf-sbom` (SPDX from the build, checked against NVD), with VEX statements (`security/vex/statements.yaml`, turned into OpenVEX per build) for triaged CVEs | a CVE affecting a component in use, unless triaged in [`docs/security/triage.md`](security/triage.md). Each triage claim is backed by a CI check, for example that the vulnerable functions aren't linked |
| Dependency changes | `actions/dependency-review-action` | new dependency with a known vulnerability or a disallowed license |
| Workflow security | actionlint, zizmor | any finding |
| Tests | GoogleTest (host), Vitest (web), pytest (simulator, probe) | any failure. Core line coverage < 80 % |
| Memory safety | host tests with `-fsanitize=address,undefined` | any sanitizer report |
| Size budgets | firmware image ≤ 90 % of the OTA slot. Web bundle ≤ 150 KB gzipped | exceeding the budget |

## Workflow hardening

- `permissions: contents: read` at workflow level. Jobs that upload SARIF get
  `security-events: write` and nothing more.
- All third-party actions pinned to a **full commit SHA** (Dependabot keeps them updated).
- No `pull_request_target`. No secrets exposed to PR builds. The release signing key is **not**
  in GitHub ([07-security.md](07-security.md#firmware-integrity)).
- The ESP-IDF container (`espressif/idf:v5.5.7`) and the tool containers (Semgrep, gitleaks,
  actionlint) are pinned by version tag **and** digest.
- Build-only npm packages with known vulnerabilities are avoided rather than ignored. For example,
  `@preact/preset-vite` was dropped in M0 because its prerender toolchain carried high-severity
  advisories. Preact JSX is configured through `tsconfig.json` instead.
- Concurrency groups cancel superseded runs on the same branch.

## GitHub repository settings (manual, one-time)

- Branch protection on `main`: require PRs, require the status checks above, require linear
  history, block force pushes.
- Enable Dependabot alerts and security updates.
- Enable secret scanning and push protection, and code scanning result upload.

> The repository is **public** ([ADR-0009](adr/0009-license-and-visibility.md)), so CodeQL code
> scanning, secret scanning with push protection, dependency review and OpenSSF Scorecard are all
> available at no cost, and results show in the Security tab. Because the repo is public, never commit
> Wi-Fi credentials, unit passwords, IP addresses from the house, or signing keys. gitleaks and push
> protection enforce this.

## Local developer checks

A `pre-commit` configuration runs clang-format, eslint, ruff and gitleaks before each commit,
so most CI failures are caught locally. `make check` (or `just check`) runs the same lint and
host tests as CI.

## Definition of done (every PR)

- [ ] All required checks green
- [ ] Tests added or updated for the behaviour change
- [ ] Docs and ADRs updated when design or behaviour changes
- [ ] No new `TODO` without a linked issue
- [ ] For changes touching Modbus writes: the write allow-list tests updated and reviewed
