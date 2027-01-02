// SPDX-License-Identifier: Apache-2.0
// Diagnostics (admin): device facts, the recent log, and the last crash report.
import { useEffect, useState } from "preact/hooks";

import { api, ApiError, downloadText } from "../api";
import { formatUptime } from "../format";
import type { Diagnostics as DiagnosticsData, Me } from "../types";

const KIB = 1024;

function kib(bytes: number): string {
  return `${Math.round(bytes / KIB)} KB`;
}

function message(err: unknown): string {
  return err instanceof ApiError ? err.message : "The controller did not answer.";
}

export function Diagnostics({ me }: { me: Me }) {
  const [diag, setDiag] = useState<DiagnosticsData | null>(null);
  const [logs, setLogs] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  const load = () => {
    setError(null);
    api.diagnostics().then(setDiag, (err: unknown) => setError(message(err)));
    api.logs().then(setLogs, (err: unknown) => setError(message(err)));
  };
  useEffect(() => {
    if (me.role === "admin") load();
  }, [me.role]);

  if (me.role !== "admin") {
    return (
      <div class="detail settings">
        <a class="back" href="#/settings">
          ← Settings
        </a>
        <p class="muted">Diagnostics are available to admins.</p>
      </div>
    );
  }

  const eraseCrash = async () => {
    if (!confirm("Delete the stored crash report?")) return;
    try {
      await api.eraseCrash();
      load();
    } catch (err) {
      setError(message(err));
    }
  };

  return (
    <div class="detail settings">
      <a class="back" href="#/settings">
        ← Settings
      </a>
      <h1>Diagnostics</h1>
      {error && (
        <p class="error" role="alert">
          {error}
        </p>
      )}

      <section class="card">
        <h2>Controller</h2>
        {diag === null ? (
          <p class="muted">Loading…</p>
        ) : (
          <dl class="rows">
            <Row label="Firmware" value={`${diag.firmware} (build ${diag.build}, ${diag.partition})`} />
            <Row label="Last start" value={diag.reset_reason} />
            <Row label="Up for" value={formatUptime(diag.uptime_s)} />
            <Row label="Free memory" value={`${kib(diag.free_heap)} (lowest ${kib(diag.min_free_heap)})`} />
            <Row label="Largest free block" value={kib(diag.largest_free_block)} />
            <Row label="Tasks" value={String(diag.tasks)} />
            <Row label="IP address" value={diag.ip ?? "not connected"} />
            <Row label="Wi-Fi signal" value={`${diag.rssi} dBm`} />
            <Row label="Clock" value={diag.time_synced ? "synchronised" : "not synchronised yet"} />
          </dl>
        )}
      </section>

      <section class="card">
        <h2>Last crash</h2>
        {diag === null ? null : diag.crash === null ? (
          <p class="muted">No crash report stored.</p>
        ) : (
          <>
            <p>
              Task <strong>{diag.crash.task || "unknown"}</strong> at {diag.crash.pc}
              {diag.crash.backtrace_complete ? "" : " (backtrace incomplete)"}.
            </p>
            <p class="muted small mono">Backtrace: {diag.crash.backtrace.join(" ") || "none"}</p>
            <p class="muted small">
              The full report ({kib(diag.crash.size)}) can be read with ESP-IDF's idf.py coredump-info and the
              matching firmware build.
            </p>
            <p>
              <a href="/api/diag/coredump" download="atrea-coredump.elf">
                Download the report
              </a>{" "}
              ·{" "}
              <button type="button" class="link danger" onClick={() => void eraseCrash()}>
                Delete
              </button>
            </p>
          </>
        )}
      </section>

      <section class="card">
        <div class="card-head">
          <h2>Recent log</h2>
          <span>
            <button type="button" class="link" onClick={load}>
              Refresh
            </button>
            {logs && (
              <button
                type="button"
                class="link"
                onClick={() => downloadText("atrea-log.txt", logs, "text/plain")}
              >
                Download
              </button>
            )}
          </span>
        </div>
        {logs === null ? <p class="muted">Loading…</p> : <pre class="log">{logs || "(empty)"}</pre>}
      </section>
    </div>
  );
}

function Row({ label, value }: { label: string; value: string }) {
  return (
    <div class="row">
      <dt>{label}</dt>
      <dd>{value}</dd>
    </div>
  );
}
