# ADR-0007: GitHub Actions CI with SAST and supply-chain checks

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The repository lives on GitHub (`hionuth/atrea_ESP32`). The owner wants CI with SAST and checks
for vulnerabilities. (The original request said GitLab. It was corrected to GitHub.)

## Decision

Use **GitHub Actions** with the checks in [08-ci-and-quality.md](../08-ci-and-quality.md):
CodeQL and Semgrep (SAST), clang-tidy and cppcheck (static analysis), gitleaks (secrets),
OSV-Scanner, npm audit, Espressif esp-idf-sbom and dependency review (dependencies), actionlint
and zizmor (workflow security), Dependabot, and OpenSSF Scorecard. Actions are pinned by SHA,
and workflows run with least-privilege permissions. The firmware signing key stays out of CI.

## Alternatives considered

- GitLab CI: the repository isn't on GitLab.
- A single "all-in-one" scanner: less coverage for embedded C++ and GitHub Actions workflows.

## Consequences

- Security-tab integration for CodeQL, secret scanning and dependency review depends on repository
  visibility (free on public, GitHub Advanced Security on private). The fallback is failing CI
  jobs with SARIF artefacts.
- Release images are signed locally, not in CI.
