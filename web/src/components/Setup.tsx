// SPDX-License-Identifier: Apache-2.0
import { useEffect, useRef, useState } from "preact/hooks";

import { api, ApiError } from "../api";
import {
  prefillFromSaved,
  savedNetworkChoice,
  type SetupForm,
  toRequest,
  validateSetup,
} from "../setup-validation";
import type { SetupConfirmation, SetupSaved, WifiNetwork } from "../types";

const OTHER = "__other__";

export function Setup({ accountsExist = false }: { accountsExist?: boolean }) {
  const [networks, setNetworks] = useState<WifiNetwork[] | null>(null);
  const [scanning, setScanning] = useState(false);
  const [choice, setChoice] = useState("");
  const [form, setForm] = useState<SetupForm>({
    ssid: "",
    wifiPassword: "",
    username: accountsExist ? "" : "admin",
    password: "",
    confirm: "",
    hosts: ["", ""],
    ports: ["502", "502"],
  });
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);
  const [done, setDone] = useState<string | null>(null);
  const [waiting, setWaiting] = useState<SetupConfirmation | null>(null);

  // While a submission waits for the button, follow its state once a second.
  useEffect(() => {
    if (!waiting) return undefined;
    const timer = setInterval(async () => {
      try {
        const s = await api.setupConfirmation();
        if (s.state === "confirmed") {
          setDone(s.ssid);
          setWaiting(null);
        } else if (s.state === "waiting") {
          setWaiting(s);
        } else {
          setWaiting(null);
          setError("The button wasn't pressed within 60 seconds, so nothing was saved. Submit again.");
        }
      } catch {
        // The controller restarts right after confirming; losing it then means it worked.
        if (waiting.remaining_s <= 2) return;
      }
    }, 1000);
    return () => clearInterval(timer);
  }, [waiting]);

  const scan = async () => {
    setScanning(true);
    try {
      setNetworks(await api.networks());
    } catch {
      setNetworks([]);
    } finally {
      setScanning(false);
    }
  };
  useEffect(() => {
    void scan();
  }, []);

  // Wi-Fi fallback: start from the saved network and unit addresses, so only what's wrong needs
  // retyping. Passwords and the admin user name are never sent back.
  const [saved, setSaved] = useState<SetupSaved | null>(null);
  useEffect(() => {
    if (!accountsExist) return;
    api
      .setupSaved()
      .then((s) => {
        setSaved(s);
        setForm((f) => prefillFromSaved(f, s));
      })
      .catch(() => undefined);
  }, [accountsExist]);
  // Select the saved network once it shows up in a scan; otherwise offer it as "Other network".
  const savedChoiceMade = useRef(false);
  useEffect(() => {
    if (savedChoiceMade.current || !saved?.wifi.ssid || networks === null) return;
    savedChoiceMade.current = true;
    if (choice !== "") return; // the user already picked something
    setChoice(savedNetworkChoice(networks, saved.wifi.ssid, OTHER));
  }, [saved, networks, choice]);

  const set = <K extends keyof SetupForm>(key: K, value: SetupForm[K]) => setForm({ ...form, [key]: value });
  const setHost = (i: 0 | 1, value: string) => {
    const hosts: [string, string] = [...form.hosts];
    hosts[i] = value;
    set("hosts", hosts);
  };
  const setPort = (i: 0 | 1, value: string) => {
    const ports: [string, string] = [...form.ports];
    ports[i] = value;
    set("ports", ports);
  };

  const submit = async (e: Event) => {
    e.preventDefault();
    const problem = validateSetup(form, accountsExist);
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      setWaiting(await api.setup(toRequest(form)));
    } catch (err) {
      if (err instanceof ApiError && err.status === 409) {
        setError(
          `Another setup is already waiting for the button${err.retryAfterS ? ` (${err.retryAfterS} s left)` : ""}. ` +
            "If that wasn't you, don't press the button; try again when it expires.",
        );
      } else {
        setError(err instanceof ApiError ? err.message : "The controller did not answer.");
      }
    } finally {
      setBusy(false);
    }
  };

  if (done !== null) {
    return (
      <main class="login">
        <section class="card login-card">
          <h1>Setup saved</h1>
          <p>The controller restarts and joins “{done}”.</p>
          <ol class="steps">
            <li>Reconnect this phone to your home Wi-Fi.</li>
            <li>
              Open <strong>https://atrea.local</strong>.
            </li>
            <li>Sign in with the account you just created.</li>
          </ol>
          <p class="muted small">
            If the controller can't join the network within 3 minutes (for example because of a mistyped password),
            the “Atrea-Setup” network appears again: join it and correct the settings.
          </p>
        </section>
      </main>
    );
  }

  if (waiting) {
    return (
      <main class="login">
        <section class="card login-card confirm" role="status">
          <h1>Press the button</h1>
          <p>
            Press the button on the Atrea controller now to confirm the setup for “{waiting.ssid}”. Its light is
            blinking white.
          </p>
          <p class="big center">{waiting.remaining_s} s</p>
          <p class="muted small">Nothing is saved until the button is pressed.</p>
        </section>
      </main>
    );
  }

  return (
    <main class="login">
      <form class="card login-card setup" onSubmit={submit}>
        <h1>{accountsExist ? "Reconnect Atrea" : "Set up Atrea"}</h1>
        <p class="muted">
          {accountsExist
            ? "The controller couldn't join its Wi-Fi network. Check the network and enter its password again."
            : "Connect the controller to your home network and create the admin account."}
        </p>

        <h2>Home Wi-Fi</h2>
        <label>
          Network
          <select
            value={choice}
            onChange={(e) => {
              const value = e.currentTarget.value;
              setChoice(value);
              set("ssid", value === OTHER ? "" : value);
            }}
          >
            <option value="">
              {networks === null ? "Scanning…" : networks.length === 0 ? "No networks found" : "Choose a network"}
            </option>
            {(networks ?? []).map((n) => (
              <option key={n.ssid} value={n.ssid} disabled={n.open}>
                {n.ssid} ({n.rssi} dBm){n.open ? " – open networks are not supported" : ""}
              </option>
            ))}
            <option value={OTHER}>Other network…</option>
          </select>
        </label>
        <button type="button" class="link" onClick={() => void scan()} disabled={scanning}>
          {scanning ? "Scanning…" : "Scan again"}
        </button>
        {choice === OTHER && (
          <label>
            Network name
            <input value={form.ssid} maxLength={32} onInput={(e) => set("ssid", e.currentTarget.value)} />
          </label>
        )}
        <label>
          Wi-Fi password
          <input
            type="password"
            autocomplete="off"
            value={form.wifiPassword}
            onInput={(e) => set("wifiPassword", e.currentTarget.value)}
          />
        </label>

        <h2>Admin account</h2>
        {accountsExist && <p class="muted small">Leave these empty to keep the existing admin account.</p>}
        <label>
          Username
          <input
            autocapitalize="none"
            autocomplete="username"
            value={form.username}
            onInput={(e) => set("username", e.currentTarget.value)}
          />
        </label>
        <label>
          Password (at least 12 characters)
          <input
            type="password"
            autocomplete="new-password"
            value={form.password}
            onInput={(e) => set("password", e.currentTarget.value)}
          />
        </label>
        <label>
          Repeat password
          <input
            type="password"
            autocomplete="new-password"
            value={form.confirm}
            onInput={(e) => set("confirm", e.currentTarget.value)}
          />
        </label>

        <h2>Ventilation units</h2>
        {(["DUPLEX 280 ECV5", "DUPLEX 380 ECV5"] as const).map((name, idx) => {
          const i = idx as 0 | 1;
          return (
            <div class="unit-fields" key={name}>
              <label>
                {name} address
                <input
                  inputMode="decimal"
                  placeholder="IP address"
                  value={form.hosts[i]}
                  onInput={(e) => setHost(i, e.currentTarget.value)}
                />
              </label>
              <label class="port">
                Port
                <input inputMode="numeric" value={form.ports[i]} onInput={(e) => setPort(i, e.currentTarget.value)} />
              </label>
            </div>
          );
        })}
        <p class="muted small">Leave an address empty if you don't use that unit. Modbus TCP uses port 502.</p>

        <p class="notice">
          After you tap <strong>Save</strong>, press the button on the Atrea controller within{" "}
          <strong>60 seconds</strong> to confirm. This makes sure only someone with the device in hand can set it
          up.
        </p>
        {error && (
          <p class="error" role="alert">
            {error}
          </p>
        )}
        <button type="submit" disabled={busy}>
          {busy ? "Saving…" : "Save"}
        </button>
      </form>
    </main>
  );
}
