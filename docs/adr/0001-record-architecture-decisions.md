# ADR-0001: Record architecture decisions

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The project is designed before it is built, and the reasons behind choices (for example, why
we never write some registers) need to survive beyond the conversation they were made in.

## Decision

Significant decisions are recorded as ADRs in `docs/adr/`, numbered in sequence, using
[the template](0000-template.md). Accepted ADRs aren't edited. They are superseded.

## Alternatives considered

- Decisions only in issues or PR descriptions: scattered and hard to find.
- One big design document: loses the history of why things changed.

## Consequences

Each design-changing PR includes an ADR, or a reference to one.
