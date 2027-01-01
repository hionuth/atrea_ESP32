# ADR-0004: Phone UI as a PWA served by the ESP32

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The owner wants to use the system from a phone, as an app or a web page, on home Wi-Fi and
through Tailscale. There is no server other than the ESP32.

## Decision

Build the UI as a **Progressive Web App** (TypeScript + Preact + Vite), embedded gzipped in the
firmware image and served by the ESP32 over HTTPS. It can be added to the phone's home screen.

## Alternatives considered

- **Native iOS/Android app:** better platform integration, but two codebases (or a cross-platform
  framework), app-store or sideloading friction, and version drift from the firmware.
- **UI hosted elsewhere (e.g. a static site) calling the device API:** needs CORS and a second
  deployment, and breaks the "standalone" constraint.
- **UI assets on a separate flash filesystem (LittleFS):** can be updated separately, but risks
  mismatch with the API. Embedding keeps one versioned artefact.

## Consequences

- The UI always matches the firmware version. OTA updates both.
- The bundle has to stay small (≤ 150 KB gzipped).
- Full PWA features (service worker) need a certificate the phone trusts. See [07-security.md](../07-security.md#transport-security).
- A native app can still be added later on the same REST/WebSocket API.
