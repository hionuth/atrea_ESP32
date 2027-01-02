# User guide

How to set up and use the Atrea controller: an M5Stack ATOM Lite (ESP32) that shows the two
DUPLEX ventilation units on your phone. This guide is for the people who live with the units;
[development.md](development.md) covers building the firmware.

- [What you need](#what-you-need)
- [The light on the controller](#the-light-on-the-controller)
- [First-time setup](#first-time-setup)
- [Everyday use](#everyday-use)
- [The schedule](#the-schedule)
- [Changing the units](#changing-the-units)
- [Trust the controller's certificate](#trust-the-controllers-certificate)
- [Add the app to your home screen](#add-the-app-to-your-home-screen)
- [Remote access with Tailscale](#remote-access-with-tailscale)
- [Settings](#settings)
- [Firmware updates](#firmware-updates)
- [Troubleshooting](#troubleshooting)
- [Factory reset](#factory-reset)

## What you need

- The controller with the firmware installed (the first install is over USB, see
  [development.md](development.md)), and a USB power supply. A phone charger is fine.
- Home Wi-Fi with a password (WPA2 or WPA3, 2.4 GHz: the ESP32 has no 5 GHz radio).
- **Modbus TCP enabled on both units.** It's the RD5 service parameter **3.15.1 Modbus TCP =
  Yes**, which needs the installer password. Ask an Atrea installer if you don't have it.
- The IP address of each unit. Give the units (and the controller) a **fixed address in your
  router** (DHCP reservation), so they don't change. In mesh systems that isolate "IoT" devices
  (for example Deco), make sure the units and the controller are **not isolated**, or the
  controller can't reach them.
- Each unit accepts **one Modbus TCP client at a time**. Another system connected to a unit over
  Modbus (for example a home automation server) blocks the controller.

## The light on the controller

| Light | Meaning |
|-------|---------|
| Blue, slowly breathing | Setup mode: join the `Atrea-Setup-…` network (see below) |
| White, blinking fast | A setup was submitted: **press the button** within 60 seconds to confirm it |
| Green | Both units online, no alarms or warnings |
| Yellow | A warning (for example a filter to change), or one unit offline |
| Red, blinking | An alarm, or no unit reachable |
| Purple | A firmware update is being installed |

## First-time setup

A new or reset controller starts in setup mode (blue light).

1. On your phone, join the Wi-Fi network **Atrea-Setup-XXXX**. It's open, with no password.
2. Open **https://192.168.4.1/** and accept the certificate warning (the controller's certificate
   is self-signed until you [make it trusted](#trust-the-controllers-certificate)).
3. Fill in the form:
   - **Home Wi-Fi:** pick your network from the list and enter its password.
   - **Admin account:** a user name and a password of at least 12 characters. This account can
     change everything; keep the password in your password manager.
   - **Ventilation units:** the IP address of each unit. Port 502 unless your installer changed
     it. Leave an address empty if you don't use that unit.
4. Tap **Save**. The page counts down: **press the button on the controller within 60 seconds**
   (its light blinks white). Nothing is saved until you press it. This stops someone nearby from
   setting up your controller through the open setup network.
5. The controller restarts and joins your Wi-Fi; the light turns green once both units answer.
6. Switch the phone back to your home Wi-Fi and open **https://atrea.local**. Sign in.

**If the Wi-Fi password was wrong:** the controller keeps trying, and after 3 minutes the setup
network appears again. Join it, open https://192.168.4.1/, and the page ("Reconnect Atrea") starts
from the saved network and unit addresses. Enter the right password, leave the admin fields empty
to keep your account, tap Save and press the button.

## Everyday use

Open **https://atrea.local** (or the controller's IP address) and sign in.

- The **dashboard** shows a card per unit: power, mode, the outdoor, supply and indoor
  temperatures, and a coloured border (green OK, yellow warning, red alarm, grey offline).
- Tap a card for the **details**: all temperatures, requested values and where they come from
  (manual, schedule, temporary), season, airflow, fan voltages, the unit's clock, and active
  alarms and warnings.
- Values update live. "Live" at the top means the connection is up; "Reconnecting" means the app
  is catching up.

Any restart of the controller (settings change, update) signs everyone out; sign in again.

## The schedule

Each unit runs its own weekly programmes, one for the heating season and one for the non-heating
season. The **Schedule** card on the unit page shows, for power and mode, whether the unit follows
its programme, runs a temporary change (and when it ends), or is on manual.

The programmes themselves are edited in the unit's own web interface (the card links to it) or on
its control panel; the controller doesn't change them.

The unit's clock decides when the programme switches. If it is more than 2 minutes off, the card
says so: set the clock on the unit's control panel.

### Letting this controller run the schedule

Instead of the units' own programmes, the controller can run the weekly programmes (Settings →
**Schedule** → **This controller**; it needs "Allow control"). Edit them on the **Schedule** page
(top right):

- For each unit, a **heating season** and a **non-heating season** week programme. Each day has up
  to 8 switch points (time, power, mode); a switch point stays in force until the next one, and a
  day without switch points continues the day before.
- **Copy to weekdays / all days**, **copy to the other season**, **copy to the other unit** save
  typing.
- **Season:** the unit's own season (it can switch by outdoor temperature), one chosen by hand,
  or by date (for example 1 October to 30 April).
- A change made on a unit's panel lasts until the next switch point. A change made in the app
  also lasts until the next switch point, or for the time you choose under **How long**.
- Without internet time (clock not synced) the controller doesn't switch anything; the units keep
  their last values. If the controller is off, the units keep their last values until it's back.

Switching back to **The units** hands control back to their own programmes.

## Changing the units

Admins can change the units from the unit page, once control is switched on.

**Switch it on** in Settings → Ventilation units → **Allow control of the units**, and save (the
controller restarts). It's off on a new or reset controller, and importing a backup never turns it
on. On a new installation, make one test change and check that it shows on the unit's own control
panel (or in Atrea's web interface) before relying on it.

On the unit page, the **Control** card offers:

- **Power:** a slider within the range the unit allows (for example 12–100 %, or Off), or
  Off / Low / High on units with constant-pressure fan control. Units whose power is set by
  external inputs can't be changed here.
- **Mode:** only the modes the unit's configuration offers.
- **Schedule | Manual:** with **Schedule** (the unit's weekly programme in charge), a change is
  temporary: choose how long under **How long** — until the schedule's next step (the unit ends
  it by itself), or for 30 minutes to 4 hours (the controller then hands it back to the
  schedule). **Manual** keeps your value until you change it again. Tapping **Schedule** during a
  temporary change ends it at once.
- **Filters replaced** resets the filter-change interval; **Reset alarms** acknowledges the
  alarms the unit lets you reset.

Each change is sent, then read back from the unit: the card says "Done" when the unit confirms
it, usually within 10–20 seconds. It may take longer while the unit is starting up, running down
or defrosting; after 90 seconds without confirmation it reports a failure. A setting changed less
than 10 seconds ago waits a moment before it is written again.

The controller only ever writes the settings Atrea lets users change (power, mode, their control
source, filter and alarm reset), never the installer's configuration. **Settings → Change log**
lists the latest changes: who, which unit, old and new value, and the result.

## Trust the controller's certificate

Out of the box the controller uses a self-signed certificate, so browsers warn about it. To get a
clean padlock, give it a certificate from your own small certificate authority (CA). You do this
once, on a computer with Python 3.11 or later and the repository checked out.

**1. Create your CA** (once):

```bash
cd tools/local-ca
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python local_ca.py init
```

It creates `~/.atrea/ca/`. The file `ca-key.pem` is the CA's private key: keep it private and
back it up (for example in your password manager, next to the firmware signing key). The CA can
only vouch for `atrea.local` and private IP addresses, so even if the key leaked it couldn't be
used to impersonate your bank or any other website.

**2. Give the controller a certificate:**

```bash
.venv/bin/python local_ca.py enroll --user <your admin user name>
```

The first time, it shows the controller's current certificate fingerprint and asks you to confirm
it. Compare it with **Settings → Certificate** in the app on a phone that already uses the
controller (or with the fingerprint the controller prints over USB at boot). Then enter your admin
password. The controller restarts with its new certificate, which names `atrea.local` and its IP
address and is valid for about two years. Run `enroll` again to renew it, or after the
controller's IP address changed.

If `atrea.local` doesn't resolve on your computer, use `--address <controller IP>`.

**3. Install the CA certificate** `~/.atrea/ca/atrea-ca.cer` on each phone and computer (send it to
yourself by e-mail, AirDrop or a cloud drive):

- **Android:** Settings → Security and privacy → More security settings → Encryption and
  credentials → Install a certificate → **CA certificate** → choose the file. (The menu names vary
  by phone maker; search the settings for "CA certificate".)
- **iPhone / iPad:** open the file and install the profile (Settings → Profile Downloaded →
  Install). Then turn it on: Settings → General → About → **Certificate Trust Settings** → enable
  the "Atrea controller local CA" entry.
- **Mac:** double-click the file to add it to Keychain Access (login keychain), open it there, and
  under Trust set "When using this certificate" to **Always Trust**.
- **Windows:** double-click → Install Certificate → Current user → Place in "Trusted Root
  Certification Authorities".

Reload https://atrea.local: no more warning. To undo, Settings → Certificate → **Use a self-signed
certificate again**, and remove the CA from your devices.

## Add the app to your home screen

With the certificate trusted:

- **Android (Chrome):** menu ⋮ → **Install app** (or Add to Home screen).
- **iPhone (Safari):** Share → **Add to Home Screen**.

## Remote access with Tailscale

The controller stays on your home network; it isn't exposed to the internet. To reach it from
outside, use [Tailscale](https://tailscale.com) with a **subnet router** at home: a device that is
always on (a Raspberry Pi, a NAS, an Apple TV, or a computer) runs Tailscale and shares your home
network with your tailnet.

1. On the always-on device, install Tailscale and advertise your home network, for example
   `sudo tailscale up --advertise-routes=192.168.1.0/24` (use your network's range). Approve the
   route in the Tailscale admin console.
2. Install Tailscale on your phone and sign in to the same tailnet.
3. Away from home, with Tailscale on, open **https://&lt;controller IP&gt;** (for example
   https://192.168.1.20). Names like `atrea.local` don't work through Tailscale, so use the IP
   address. With a [certificate from your CA](#trust-the-controllers-certificate), which includes
   the IP, there is no warning.

## Settings

Tap **Settings** at the top right. Everyone can change their own password. Admins also see:

- **Ventilation units:** the unit addresses and the time zone (a POSIX TZ string; Romania is
  `EET-2EEST,M3.5.0/3,M10.5.0/4`). Saving restarts the controller.
- **Users:** up to 4 accounts, as admin or **view only**. You can set a new password for another
  user or delete them; they are signed out at once. You can't delete your own account.
- **Firmware:** install an update (see below).
- **Certificate:** which certificate the controller uses, until when, and its fingerprint.
- **Backup:** export the unit addresses and time zone to a file, and import it on a new or reset
  controller. The file has no passwords and no Wi-Fi settings.
- **Diagnostics:** controller details (version, last restart reason, memory, Wi-Fi signal), the
  recent log, and the last crash report if there is one (download it for a bug report, or delete
  it).

## Firmware updates

Updates are installed from **Settings → Firmware** and must be signed with your signing key
(created once with `tools/signing/new-key.sh`, see [development.md](development.md#signing-key-and-over-the-air-updates)).

1. Choose the signed file (`atrea_controller-signed.bin`) and tap **Install**. The light turns
   purple during the upload (about 15 seconds).
2. The controller checks the signature, restarts into the new version, and you sign in again.
3. During its first minute the new version checks itself. If it doesn't start properly, the
   controller returns to the previous version by itself within 5 minutes.

An older version is refused unless you tick **Allow an older version**.

## Troubleshooting

| Problem | What to do |
|---------|------------|
| `atrea.local` doesn't open | Use the controller's IP address (shown in your router, or in Settings → Diagnostics). Some networks and Android versions don't resolve `.local` names. |
| A unit shows **offline** | Check the unit is powered and on the network, Modbus TCP is enabled (3.15.1), no other Modbus client is connected to it, and the address in Settings is right. After the controller loses power, a unit may keep the old connection for a few minutes before it accepts the controller again. |
| The light is yellow or red | Open the app: the unit card says which warning or alarm is active (for example a clogged filter). |
| The setup network **Atrea-Setup** appears again | The controller couldn't join your Wi-Fi for 3 minutes after starting (changed password, router replaced). Join it and enter the new Wi-Fi details; your accounts and settings stay. |
| The browser warns about the certificate | [Trust the controller's certificate](#trust-the-controllers-certificate). If you already did: the controller's IP may have changed (re-run `enroll`), or the certificate expired (Settings → Certificate shows the date). |
| "Too many failed sign-in attempts" | Wait; the delay grows with repeated failures from the same device and is at most 15 minutes. |
| Forgot the admin password | Another admin can set a new one. Otherwise, a [factory reset](#factory-reset). |
| A change on the unit page failed | "Control is switched off": see [Changing the units](#changing-the-units). "Didn't confirm in time": the unit may be in start-up or defrost; try again later. "Not allowed": the unit's configuration doesn't offer that value. |
| An update was refused | The message says why: not signed with your key, an older version, or not a firmware file. |
| The controller restarted by itself | Settings → Diagnostics shows the reason and, after a crash, a report you can download for a bug report. |

## Factory reset

Erases the Wi-Fi settings, accounts, unit addresses and the certificate (the firmware stays):

1. Unplug the controller.
2. Hold its button down, plug it in, and **keep holding for 10 seconds**.
3. It restarts in setup mode (blue light). Go through [first-time setup](#first-time-setup) again.

If you use a local CA, run `local_ca.py enroll` again after the setup: the controller has a new key.
