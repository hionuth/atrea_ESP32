# 02 — Architecture overview

## System context

```mermaid
flowchart LR
    user([Household member<br/>phone browser / PWA])
    ts[[Tailscale<br/>subnet router on LAN]]
    esp[ATOM Lite ESP32<br/>Atrea controller]
    u1[DUPLEX 280 ECV5<br/>RD5 controller]
    u2[DUPLEX 380 ECV5<br/>RD5 controller]
    ntp[(NTP servers)]

    user -- "HTTPS + WebSocket<br/>(home Wi-Fi)" --> esp
    user -. "HTTPS via Tailscale<br/>(away from home)" .-> ts -.-> esp
    esp -- "Modbus TCP :502" --> u1
    esp -- "Modbus TCP :502" --> u2
    esp -- "SNTP" --> ntp
```

- The **ESP32 is the only Modbus client** of both units. RD5 accepts one Modbus TCP connection
  at a time, so any other Modbus client would compete with it
  ([open question Q3](10-open-questions.md)).
- The RD5 built-in web UI and the CP-Touch controller keep working as before. The ESP32 doesn't
  replace them.
- The phone talks only to the ESP32. It never talks to the units directly.
- For remote access, a Tailscale subnet router (or exit node) on the LAN routes to the ESP32's LAN
  address. The ESP32 runs no VPN client and has no port open to the internet.

## Building blocks (firmware)

```mermaid
flowchart TB
    subgraph net[Network layer]
        wifi[Wi-Fi manager<br/>STA + setup AP]
        sntp[Time sync<br/>SNTP + TZ]
    end

    subgraph core[Core domain — portable C++, host-tested]
        codec[Modbus TCP codec<br/>MBAP, FC01/02/03/04/05/06/16]
        map[RD5 register map<br/>decode / encode / validation]
        model[Unit state model<br/>cache + freshness]
        sched[Scheduler<br/>Mode A / Mode B]
        policy[Write policy<br/>allow-list, rate limit, read-back]
    end

    subgraph io[Device I/O]
        client[Modbus client task<br/>one per unit]
        poll[Poll planner<br/>≥5 s batch spacing]
    end

    subgraph edge[Edge]
        http[HTTPS server<br/>REST + WebSocket]
        auth[Auth and sessions]
        ui[Embedded PWA assets]
        ota[OTA updater<br/>signed images, rollback]
    end

    subgraph plat[Platform]
        nvs[(NVS config + secrets)]
        log[Log ring buffer + audit log]
        led[Status LED / button]
        wdt[Watchdogs]
    end

    poll --> client --> codec
    client --> map --> model
    sched --> policy --> client
    http --> auth
    http --> model
    http --> policy
    http --> sched
    http --> ota
    http --> ui
    sntp --> sched
    model --> led
    auth --> nvs
    sched --> nvs
```

Each block is described in [03-firmware-design.md](03-firmware-design.md).

## Key data flows

### Monitoring (phase 1)

```mermaid
sequenceDiagram
    participant P as Poll planner
    participant C as Modbus client (unit N)
    participant U as RD5 unit N
    participant M as State model
    participant H as HTTP/WS server
    participant B as Browser

    loop every poll group interval
        P->>C: next batch (e.g. temperatures I10211–I10215)
        C->>U: FC04 read input registers
        U-->>C: values
        C->>M: decoded values + timestamp
        M-->>H: change event
        H-->>B: WebSocket delta
    end
```

### Control (phase 2)

```mermaid
sequenceDiagram
    participant B as Browser (admin)
    participant H as HTTP server
    participant W as Write policy
    participant C as Modbus client
    participant U as RD5 unit

    B->>H: POST /api/units/1/power {value: 60}
    H->>W: validate (role, range for H10510, rate limit)
    W->>C: enqueue write job
    C->>U: FC06 H10708 = 60
    alt control source is Schedule (H10700 = 1)
        C->>U: FC06 H10700 = 2 (Temporary)
    end
    C->>U: FC03 read H10704 (read-back, after the spacing rule)
    U-->>C: 60
    C-->>H: job result OK
    H-->>B: 200 + WS update
```

## Deployment

| Item | Choice |
|------|--------|
| Hardware | M5Stack ATOM Lite (ESP32-PICO-D4, 4 MB flash), USB-C power, somewhere with good Wi-Fi coverage |
| Network | Home Wi-Fi (2.4 GHz). DHCP reservation for the ESP32 and for both units (Modbus targets are configured by IP) |
| Name | mDNS `atrea.local`. In the tailnet, reached through the subnet route |
| Updates | OTA through the web UI. USB flashing only for first install or recovery |

## Why this shape

- **Single device, no broker** meets C1. It also keeps the unit-safety logic (write allow-list,
  rate limiting) in one place that can be tested.
- **Portable core and thin platform layer**: everything that decides *what* to read or write
  is plain C++ without ESP-IDF dependencies. That makes it testable on a laptop and in CI against
  a simulated RD5 unit ([ADR-0003](adr/0003-own-modbus-client.md)).
- **UI served from the device** ([ADR-0004](adr/0004-pwa-served-from-device.md)): nothing to
  install, the UI version always matches the firmware, and it works offline from the internet.
