// SPDX-License-Identifier: Apache-2.0
// Settings: own password (everyone); unit addresses and users (admin).
import { useEffect, useState } from "preact/hooks";

import { api, ApiError, downloadText, uploadFirmware } from "../api";
import { validateNewPassword, validateTimezone, validateUnits, validateUsername } from "../setup-validation";
import type { AuditEntry, CertificateInfo, DeviceConfig, Me, Role, UserEntry } from "../types";

const UNIT_NAMES = ["DUPLEX 280 ECV5", "DUPLEX 380 ECV5"] as const;
const RESTART_RELOAD_MS = 15_000;

function message(err: unknown): string {
  return err instanceof ApiError ? err.message : "The controller did not answer.";
}

function Status({ error, ok }: { error: string | null; ok: string | null }) {
  if (error)
    return (
      <p class="error" role="alert">
        {error}
      </p>
    );
  if (ok)
    return (
      <p class="ok" role="status">
        {ok}
      </p>
    );
  return null;
}

export function Settings({ me, onSignedOut }: { me: Me; onSignedOut: () => void }) {
  return (
    <div class="detail settings">
      <a class="back" href="#/">
        ← Back
      </a>
      <h1>Settings</h1>
      <OwnPassword me={me} />
      {me.role === "admin" ? (
        <>
          <Units />
          <Users me={me} onSignedOut={onSignedOut} />
          <ScheduleMode />
          <ChangeLog />
          <Firmware />
          <Certificate />
          <Backup />
          <section class="card">
            <h2>Diagnostics</h2>
            <p class="muted small">Device details, the recent log and crash reports.</p>
            <a href="#/diagnostics">Open diagnostics →</a>
          </section>
        </>
      ) : (
        <p class="muted small">Signed in as {me.username} (view only). An admin can change the other settings.</p>
      )}
    </div>
  );
}

export function OwnPassword({ me }: { me: Me }) {
  const [current, setCurrent] = useState("");
  const [next, setNext] = useState("");
  const [confirm, setConfirm] = useState("");
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [ok, setOk] = useState<string | null>(null);

  const submit = async (e: Event) => {
    e.preventDefault();
    setOk(null);
    const problem = current === "" ? "Enter your current password." : validateNewPassword(me.username, next, confirm);
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      await api.changeOwnPassword(current, next);
      setCurrent("");
      setNext("");
      setConfirm("");
      setOk("Password changed. Other devices signed in as you have been signed out.");
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
    }
  };

  return (
    <form class="card form" onSubmit={submit}>
      <h2>My password</h2>
      <p class="muted small">Signed in as {me.username}.</p>
      {/* Lets password managers file the new password under the right account. */}
      <input type="text" class="visually-hidden" autocomplete="username" value={me.username} readOnly tabIndex={-1} />
      <label>
        Current password
        <input
          type="password"
          autocomplete="current-password"
          value={current}
          onInput={(e) => setCurrent(e.currentTarget.value)}
        />
      </label>
      <label>
        New password (at least 12 characters)
        <input type="password" autocomplete="new-password" value={next} onInput={(e) => setNext(e.currentTarget.value)} />
      </label>
      <label>
        Repeat new password
        <input
          type="password"
          autocomplete="new-password"
          value={confirm}
          onInput={(e) => setConfirm(e.currentTarget.value)}
        />
      </label>
      <Status error={error} ok={ok} />
      <button type="submit" disabled={busy}>
        {busy ? "Saving…" : "Change password"}
      </button>
    </form>
  );
}

function Units() {
  const [config, setConfig] = useState<DeviceConfig | null>(null);
  const [hosts, setHosts] = useState<[string, string]>(["", ""]);
  const [ports, setPorts] = useState<[string, string]>(["502", "502"]);
  const [timezone, setTimezone] = useState("");
  const [controlEnabled, setControlEnabled] = useState(false);
  const [busy, setBusy] = useState(false);
  const [restarting, setRestarting] = useState(false);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    api.config().then(
      (c) => {
        setConfig(c);
        setHosts([c.units[0]?.host ?? "", c.units[1]?.host ?? ""]);
        setPorts([String(c.units[0]?.port ?? 502), String(c.units[1]?.port ?? 502)]);
        setTimezone(c.timezone);
        setControlEnabled(c.control_enabled);
      },
      (err: unknown) => setError(message(err)),
    );
  }, []);

  useEffect(() => {
    if (!restarting) return undefined;
    const timer = setTimeout(() => location.reload(), RESTART_RELOAD_MS);
    return () => clearTimeout(timer);
  }, [restarting]);

  const submit = async (e: Event) => {
    e.preventDefault();
    const problem = validateUnits(hosts, ports) ?? validateTimezone(timezone.trim());
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      await api.saveSettings(
        [0, 1].map((i) => ({ host: (hosts[i] ?? "").trim(), port: Number(ports[i]) })),
        timezone.trim(),
        controlEnabled,
      );
      setRestarting(true);
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
    }
  };

  if (restarting) {
    return (
      <section class="card" role="status">
        <h2>Ventilation units</h2>
        <p>Saved. The controller restarts to use the new settings; this page reloads in a few seconds.</p>
      </section>
    );
  }

  return (
    <form class="card form" onSubmit={submit}>
      <h2>Ventilation units</h2>
      {UNIT_NAMES.map((name, idx) => {
        const i = idx as 0 | 1;
        return (
          <div class="unit-fields" key={name}>
            <label>
              {name} address
              <input
                inputMode="decimal"
                placeholder="IP address"
                value={hosts[i]}
                onInput={(e) => {
                  const h: [string, string] = [...hosts];
                  h[i] = e.currentTarget.value;
                  setHosts(h);
                }}
              />
            </label>
            <label class="port">
              Port
              <input
                inputMode="numeric"
                value={ports[i]}
                onInput={(e) => {
                  const p: [string, string] = [...ports];
                  p[i] = e.currentTarget.value;
                  setPorts(p);
                }}
              />
            </label>
          </div>
        );
      })}
      <p class="muted small">Leave an address empty if you don't use that unit.</p>
      <label>
        Time zone (POSIX TZ)
        <input
          autocapitalize="none"
          spellcheck={false}
          value={timezone}
          onInput={(e) => setTimezone(e.currentTarget.value)}
        />
      </label>
      <p class="muted small">
        Romania: EET-2EEST,M3.5.0/3,M10.5.0/4. Used for the clock and the schedules.
      </p>
      <label class="check">
        <input
          type="checkbox"
          checked={controlEnabled}
          onChange={(e) => {
            const on = e.currentTarget.checked;
            if (
              on &&
              !confirm(
                "Allow this controller to change the units (power, mode, control source, filter and alarm reset)? Only the settings Atrea allows users to change are ever written.",
              )
            )
              return;
            setControlEnabled(on);
          }}
        />
        Allow control of the units
      </label>
      <p class="muted small">
        Off: the controller only reads the units. On: admins can change power and mode from the unit pages. Saving
        restarts the controller (about 10 seconds).
      </p>
      {config && (
        <p class="muted small">
          Wi-Fi: {config.wifi.ssid}. If the network changes, the controller opens its “Atrea-Setup” network 3 minutes
          after it can't connect, so you can enter the new one.
        </p>
      )}
      <Status error={error} ok={null} />
      <button type="submit" disabled={busy || config === null}>
        {busy ? "Saving…" : "Save and restart"}
      </button>
    </form>
  );
}

function Users({ me, onSignedOut }: { me: Me; onSignedOut: () => void }) {
  const [users, setUsers] = useState<UserEntry[] | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [ok, setOk] = useState<string | null>(null);
  const [resetFor, setResetFor] = useState<string | null>(null);

  const load = () =>
    api.users().then(setUsers, (err: unknown) => {
      if (err instanceof ApiError && err.status === 401) onSignedOut();
      else setError(message(err));
    });
  useEffect(() => {
    void load();
  }, []);

  const remove = async (name: string) => {
    if (!confirm(`Delete the account “${name}”? They are signed out at once.`)) return;
    setError(null);
    setOk(null);
    try {
      await api.deleteUser(name);
      setOk(`Deleted ${name}.`);
      await load();
    } catch (err) {
      setError(message(err));
    }
  };

  return (
    <section class="card form">
      <h2>Users</h2>
      {users === null ? (
        <p class="muted">Loading…</p>
      ) : (
        <ul class="users">
          {users.map((u) => (
            <li key={u.username}>
              <div class="user-row">
                <span>
                  <strong>{u.username}</strong> <span class="muted small">{u.role === "admin" ? "admin" : "view only"}</span>
                  {u.username === me.username && <span class="muted small"> (you)</span>}
                </span>
                {u.username !== me.username && (
                  <span>
                    <button
                      type="button"
                      class="link"
                      onClick={() => setResetFor(resetFor === u.username ? null : u.username)}
                    >
                      New password
                    </button>
                    <button type="button" class="link danger" onClick={() => void remove(u.username)}>
                      Delete
                    </button>
                  </span>
                )}
              </div>
              {resetFor === u.username && (
                <ResetPassword
                  username={u.username}
                  onDone={(text) => {
                    setResetFor(null);
                    setOk(text);
                  }}
                />
              )}
            </li>
          ))}
        </ul>
      )}
      <Status error={error} ok={ok} />
      {users !== null && users.length < 4 ? (
        <AddUser
          onAdded={async (name) => {
            setOk(`Added ${name}.`);
            setError(null);
            await load();
          }}
        />
      ) : (
        users !== null && <p class="muted small">The controller keeps at most 4 accounts.</p>
      )}
    </section>
  );
}

function ResetPassword({ username, onDone }: { username: string; onDone: (text: string) => void }) {
  const [password, setPassword] = useState("");
  const [confirmValue, setConfirmValue] = useState("");
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  const submit = async (e: Event) => {
    e.preventDefault();
    const problem = validateNewPassword(username, password, confirmValue);
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      await api.resetPassword(username, password);
      onDone(`New password set for ${username}; they are signed out everywhere.`);
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
    }
  };

  return (
    <form class="subform" onSubmit={submit}>
      <label>
        New password for {username}
        <input
          type="password"
          autocomplete="new-password"
          value={password}
          onInput={(e) => setPassword(e.currentTarget.value)}
        />
      </label>
      <label>
        Repeat
        <input
          type="password"
          autocomplete="new-password"
          value={confirmValue}
          onInput={(e) => setConfirmValue(e.currentTarget.value)}
        />
      </label>
      <Status error={error} ok={null} />
      <button type="submit" disabled={busy}>
        {busy ? "Saving…" : "Set password"}
      </button>
    </form>
  );
}

function AddUser({ onAdded }: { onAdded: (name: string) => Promise<void> }) {
  const [username, setUsername] = useState("");
  const [role, setRole] = useState<Role>("viewer");
  const [password, setPassword] = useState("");
  const [confirmValue, setConfirmValue] = useState("");
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  const submit = async (e: Event) => {
    e.preventDefault();
    const name = username.trim();
    const problem =
      validateUsername(name) ??
      (name === "me" ? "“me” is reserved; choose another name." : null) ??
      validateNewPassword(name, password, confirmValue);
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      await api.addUser(name, password, role);
      setUsername("");
      setPassword("");
      setConfirmValue("");
      setRole("viewer");
      await onAdded(name);
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
    }
  };

  return (
    <form class="subform" onSubmit={submit}>
      <h3>Add a user</h3>
      <label>
        Username
        <input
          autocapitalize="none"
          autocomplete="off"
          value={username}
          onInput={(e) => setUsername(e.currentTarget.value)}
        />
      </label>
      <label>
        Role
        <select value={role} onChange={(e) => setRole(e.currentTarget.value as Role)}>
          <option value="viewer">View only</option>
          <option value="admin">Admin (can change settings and users)</option>
        </select>
      </label>
      <label>
        Password (at least 12 characters)
        <input
          type="password"
          autocomplete="new-password"
          value={password}
          onInput={(e) => setPassword(e.currentTarget.value)}
        />
      </label>
      <label>
        Repeat password
        <input
          type="password"
          autocomplete="new-password"
          value={confirmValue}
          onInput={(e) => setConfirmValue(e.currentTarget.value)}
        />
      </label>
      <Status error={error} ok={null} />
      <button type="submit" disabled={busy}>
        {busy ? "Adding…" : "Add user"}
      </button>
    </form>
  );
}

const MAX_IMAGE_BYTES = 0x1c0000; // one OTA slot
const IMAGE_MAGIC = 0xe9;

/** Quick checks before a 1 MB upload; the controller checks everything again. */
export async function precheckImage(file: Blob): Promise<string | null> {
  if (file.size > MAX_IMAGE_BYTES) return "This file is too large to be firmware for the controller.";
  const first = new Uint8Array(await file.slice(0, 1).arrayBuffer());
  if (first[0] !== IMAGE_MAGIC) return "This file is not a firmware image (choose the signed .bin file).";
  return null;
}

function Firmware() {
  const [current, setCurrent] = useState<string | null>(null);
  const [file, setFile] = useState<File | null>(null);
  const [allowOlder, setAllowOlder] = useState(false);
  const [progress, setProgress] = useState<number | null>(null);
  const [installed, setInstalled] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    api.health().then(
      (h) => setCurrent(h.firmware),
      () => setCurrent(null),
    );
  }, []);

  useEffect(() => {
    if (!installed) return undefined;
    const timer = setTimeout(() => location.reload(), RESTART_RELOAD_MS + 5_000);
    return () => clearTimeout(timer);
  }, [installed]);

  const submit = async (e: Event) => {
    e.preventDefault();
    setError(null);
    if (!file) {
      setError("Choose the signed firmware file first.");
      return;
    }
    const problem = await precheckImage(file);
    if (problem) {
      setError(problem);
      return;
    }
    setProgress(0);
    try {
      const result = await uploadFirmware(file, allowOlder, setProgress);
      setInstalled(result.version);
    } catch (err) {
      setError(message(err));
    } finally {
      setProgress(null);
    }
  };

  if (installed) {
    return (
      <section class="card" role="status">
        <h2>Firmware</h2>
        <p>
          Firmware {installed} is installed and the controller is restarting. This page reloads in about 20 seconds;
          sign in again then.
        </p>
        <p class="muted small">
          The new firmware checks itself during its first minute. If it doesn't start properly, the controller goes back
          to {current ?? "the previous version"} by itself within 5 minutes.
        </p>
      </section>
    );
  }

  const uploading = progress !== null;
  return (
    <form class="card form" onSubmit={submit}>
      <h2>Firmware</h2>
      <p class="muted small">
        Running version {current ?? "…"}. Only images signed with this controller's key are accepted.
      </p>
      <label>
        Signed firmware file (.bin)
        <input
          type="file"
          accept=".bin,application/octet-stream"
          disabled={uploading}
          onChange={(e) => setFile(e.currentTarget.files?.[0] ?? null)}
        />
      </label>
      <label class="check">
        <input
          type="checkbox"
          checked={allowOlder}
          disabled={uploading}
          onChange={(e) => setAllowOlder(e.currentTarget.checked)}
        />
        Allow an older version
      </label>
      {uploading && (
        <p class="muted small">
          <progress max={1} value={progress} /> {progress < 1 ? `Uploading ${Math.round(progress * 100)} %` : "Checking the signature…"}
        </p>
      )}
      <Status error={error} ok={null} />
      <button type="submit" disabled={uploading}>
        {uploading ? "Installing…" : "Install"}
      </button>
    </form>
  );
}

function Backup() {
  const [error, setError] = useState<string | null>(null);
  const [ok, setOk] = useState<string | null>(null);
  const [restarting, setRestarting] = useState(false);

  useEffect(() => {
    if (!restarting) return undefined;
    const timer = setTimeout(() => location.reload(), RESTART_RELOAD_MS);
    return () => clearTimeout(timer);
  }, [restarting]);

  const exportNow = async () => {
    setError(null);
    try {
      const config = await api.exportConfig();
      downloadText(`atrea-config-${new Date().toISOString().slice(0, 10)}.json`, JSON.stringify(config, null, 2));
      setOk("Downloaded. The file holds the unit addresses and the time zone; no passwords.");
    } catch (err) {
      setError(message(err));
    }
  };

  const importFile = async (file: File | undefined) => {
    if (!file) return;
    setError(null);
    setOk(null);
    let config: unknown;
    try {
      config = JSON.parse(await file.text());
    } catch {
      setError("This file is not a configuration export (not JSON).");
      return;
    }
    if (!confirm("Replace the unit addresses and time zone with the ones in this file? The controller restarts.")) return;
    try {
      await api.importConfig(config);
      setRestarting(true);
    } catch (err) {
      setError(message(err));
    }
  };

  if (restarting) {
    return (
      <section class="card" role="status">
        <h2>Backup</h2>
        <p>Imported. The controller restarts with these settings; this page reloads in a few seconds.</p>
      </section>
    );
  }

  return (
    <section class="card form">
      <h2>Backup</h2>
      <p class="muted small">
        Export the settings to a file, and import them on a new or reset controller. Wi-Fi and accounts are not
        included: they are set up on the device.
      </p>
      <button type="button" onClick={() => void exportNow()}>
        Export settings
      </button>
      <label>
        Import a settings file
        <input
          type="file"
          accept=".json,application/json"
          onChange={(e) => void importFile(e.currentTarget.files?.[0])}
        />
      </label>
      <Status error={error} ok={ok} />
    </section>
  );
}

function Certificate() {
  const [cert, setCert] = useState<CertificateInfo | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [restarting, setRestarting] = useState(false);

  useEffect(() => {
    api.certificate().then(setCert, (err: unknown) => setError(message(err)));
  }, []);
  useEffect(() => {
    if (!restarting) return undefined;
    const timer = setTimeout(() => location.reload(), RESTART_RELOAD_MS);
    return () => clearTimeout(timer);
  }, [restarting]);

  const restore = async () => {
    if (!confirm("Go back to a self-signed certificate? Browsers will warn again until you enroll a new one.")) return;
    try {
      await api.restoreSelfSigned();
      setRestarting(true);
    } catch (err) {
      setError(message(err));
    }
  };

  return (
    <section class="card">
      <h2>Certificate</h2>
      {restarting ? (
        <p role="status">Restarting with a self-signed certificate; this page reloads in a few seconds.</p>
      ) : cert === null ? (
        error ? <Status error={error} ok={null} /> : <p class="muted">Loading…</p>
      ) : (
        <>
          <p>
            {cert.self_signed
              ? "Self-signed: browsers show a warning. Use tools/local-ca to give the controller a trusted certificate (see the user guide)."
              : `Issued by your local CA (${cert.issuer.replace(/^CN=/, "").split(",")[0]}).`}
          </p>
          <dl class="rows">
            <div class="row">
              <dt>Names</dt>
              <dd>{cert.names}</dd>
            </div>
            <div class="row">
              <dt>Valid until</dt>
              <dd>{cert.not_after} UTC</dd>
            </div>
          </dl>
          <p class="muted small mono">SHA-256 fingerprint: {cert.fingerprint}</p>
          {!cert.self_signed && (
            <button type="button" class="link danger" onClick={() => void restore()}>
              Use a self-signed certificate again
            </button>
          )}
        </>
      )}
    </section>
  );
}

const ACTION_LABEL: Record<string, string> = {
  power: "power",
  mode: "mode",
  "control-source": "control source",
  "filter-reset": "filter reset",
  "alarm-reset": "alarm reset",
};
const MODE_NAMES = ["off", "automatic", "ventilation", "circulation + ventilation", "circulation", "night precooling", "disbalance", "overpressure"];

/** "power 35 → 60", "mode ventilation → off", "power source manual → schedule". */
export function describeAudit(e: AuditEntry): string {
  const action = ACTION_LABEL[e.action] ?? e.action;
  if (e.action === "filter-reset" || e.action === "alarm-reset") return action;
  if (e.action === "control-source") {
    const name = (v: number) => (v === 0 ? "manual" : v === 1 ? "schedule" : "temporary");
    return `${e.parameter ?? ""} source ${name(e.previous)} → ${name(e.value)}`;
  }
  if (e.action === "mode") return `mode ${MODE_NAMES[e.previous] ?? e.previous} → ${MODE_NAMES[e.value] ?? e.value}`;
  return `${action} ${e.previous} → ${e.value}`;
}

function ChangeLog() {
  const [entries, setEntries] = useState<AuditEntry[] | null>(null);
  const [error, setError] = useState<string | null>(null);
  useEffect(() => {
    api.audit().then(setEntries, (err: unknown) => setError(message(err)));
  }, []);
  return (
    <section class="card">
      <h2>Change log</h2>
      {error ? (
        <Status error={error} ok={null} />
      ) : entries === null ? (
        <p class="muted">Loading…</p>
      ) : entries.length === 0 ? (
        <p class="muted">No changes made from the controller yet.</p>
      ) : (
        <ul class="users">
          {entries.map((e, i) => (
            <li key={i}>
              <div class="user-row">
                <span>
                  Unit {e.unit}: {describeAudit(e)} <span class="muted small">by {e.user}</span>
                </span>
                <span class={`small ${e.result === "succeeded" ? "ok" : "error"}`}>
                  {e.result}
                  {" · "}
                  <span class="muted">
                    {e.time !== null ? new Date(e.time * 1000).toLocaleString() : `${Math.round(e.uptime_s / 60)} min after start`}
                  </span>
                </span>
              </div>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}

function ScheduleMode() {
  const [config, setConfig] = useState<DeviceConfig | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [restarting, setRestarting] = useState(false);
  useEffect(() => {
    api.config().then(setConfig, (err: unknown) => setError(message(err)));
  }, []);
  useEffect(() => {
    if (!restarting) return undefined;
    const timer = setTimeout(() => location.reload(), RESTART_RELOAD_MS);
    return () => clearTimeout(timer);
  }, [restarting]);

  const choose = async (mode: "unit" | "controller") => {
    if (!config || mode === config.schedule_mode) return;
    const text =
      mode === "controller"
        ? "Let this controller run the weekly programmes? It sets the units' power and mode to Manual and switches them at the times in Schedule. The units' own programmes stay stored, unused."
        : "Hand the schedule back to the units? Their own weekly programmes take over again.";
    if (!confirm(text)) return;
    setError(null);
    try {
      await api.saveSettings(config.units, config.timezone, config.control_enabled, mode);
      setRestarting(true);
    } catch (err) {
      setError(message(err));
    }
  };

  if (restarting) {
    return (
      <section class="card" role="status">
        <h2>Schedule</h2>
        <p>Saved. The controller restarts; this page reloads in a few seconds.</p>
      </section>
    );
  }
  const mode = config?.schedule_mode ?? "unit";
  return (
    <section class="card form">
      <h2>Schedule</h2>
      <p class="muted small">Who runs the weekly programmes for the heating and non-heating season.</p>
      <div class="segmented" role="group" aria-label="Who runs the schedule">
        <button type="button" aria-pressed={mode === "unit"} class={mode === "unit" ? "on" : ""} disabled={!config} onClick={() => void choose("unit")}>
          The units
        </button>
        <button
          type="button"
          aria-pressed={mode === "controller"}
          class={mode === "controller" ? "on" : ""}
          disabled={!config || !config.control_enabled}
          onClick={() => void choose("controller")}
        >
          This controller
        </button>
      </div>
      <p class="muted small">
        {mode === "unit"
          ? "The units run their own programmes, edited in their web interface or on their panel. The unit page shows what's in effect and offers timed changes."
          : "This controller switches the units at the times in Schedule (edit them there). Changes made on a unit's panel last until the next switch point."}
        {config && !config.control_enabled && " This controller can run the programmes once control of the units is allowed."}
      </p>
      <Status error={error} ok={null} />
    </section>
  );
}
