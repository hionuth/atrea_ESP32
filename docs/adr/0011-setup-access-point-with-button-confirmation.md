# ADR-0011: First-time setup through an open access point confirmed by the button

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

A new or factory-reset device has no Wi-Fi settings and no account. It must be set up from a
phone without a computer or serial cable. The first version used a WPA2 setup network whose
password was printed on the serial console. The owner asked for a setup network without a
password.

An open setup network alone would let anyone in Wi-Fi range finish setup first. They would choose
the admin account, the Wi-Fi the device joins and the addresses it polls.

## Decision

- In setup mode the device opens the **open** access point `Atrea-Setup-XXXX` (last two bytes of
  its MAC) and serves the setup page at `https://192.168.4.1`.
- A submitted setup is validated and then held as **pending**. It takes effect only when the
  **button on the device is pressed within 60 seconds** (LED: fast white blink). Then the
  configuration and the admin account are stored and the device restarts onto the home Wi-Fi.
- While one submission waits, **others are refused** (409, with the time left). Nobody can swap in
  their own submission just before the owner presses the button. The page shows which network
  the pending submission is for.
- Setup mode runs only while the device has no Wi-Fi configuration or no account. After setup the
  access point is off. A factory reset (button held for 10 s at power-on) brings it back.
- The setup API routes exist only in setup mode (404 otherwise). In setup mode every other API
  route answers 409.

## Alternatives considered

- **WPA2 with a per-device password on the serial console or a label:** strong, but needs a
  console or a label, which the owner didn't want.
- **Open network without confirmation:** anyone in range could take over setup.
- **BLE provisioning:** adds the BLE stack for a one-time step (see docs/06).

## Consequences

- Setting up or re-setting up the device needs physical access, which is also what the factory
  reset needs.
- The home Wi-Fi password travels over HTTPS. A passive listener on the open network can't read
  it. An active attacker could present their own certificate, which the fingerprint check on the
  page reveals.
- **Wi-Fi fallback:** if the home Wi-Fi has never connected 3 minutes after boot (for example a
  mistyped password), the same open setup network opens next to the station, which keeps
  retrying. The admin fields are optional there: empty keeps the existing accounts. The button
  confirmation still applies. The setup network closes as soon as the home Wi-Fi connects. This
  only happens at boot; a Wi-Fi outage later only triggers the normal reconnect (1–60 s backoff).
  If the home Wi-Fi is down for more than 3 minutes while the device starts (e.g. after a power
  cut), the setup network is visible until it returns, but changing anything needs the button.
