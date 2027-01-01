// SPDX-License-Identifier: Apache-2.0
// Live unit data: WebSocket snapshots, with reconnect and a polling fallback while it's down.
import type { Snapshot, Unit } from "./types";

export type LiveStatus = "connecting" | "live" | "polling" | "offline";

export interface LiveOptions {
  onUnits: (units: Unit[]) => void;
  onStatus: (status: LiveStatus) => void;
  onUnauthorized: () => void;
  fetchUnits: () => Promise<Unit[]>;
  createSocket?: (url: string) => WebSocket;
  pollMs?: number;
}

const MAX_BACKOFF_MS = 30_000;

export function parseSnapshot(data: unknown): Unit[] | null {
  if (typeof data !== "string") return null;
  try {
    const msg = JSON.parse(data) as Partial<Snapshot>;
    return msg.type === "snapshot" && Array.isArray(msg.units) ? msg.units : null;
  } catch {
    return null;
  }
}

export function backoffMs(attempt: number): number {
  return Math.min(MAX_BACKOFF_MS, 1000 * 2 ** Math.max(0, attempt));
}

/** Starts live updates; returns a function that stops them. */
export function startLive(opts: LiveOptions): () => void {
  const pollMs = opts.pollMs ?? 20_000;
  const create = opts.createSocket ?? ((url: string) => new WebSocket(url));
  let socket: WebSocket | null = null;
  let attempt = 0;
  let stopped = false;
  let reconnectTimer: ReturnType<typeof setTimeout> | undefined;
  let pollTimer: ReturnType<typeof setInterval> | undefined;

  const poll = async () => {
    try {
      opts.onUnits(await opts.fetchUnits());
      opts.onStatus("polling");
    } catch (e) {
      if ((e as { status?: number }).status === 401) {
        opts.onUnauthorized();
      } else {
        opts.onStatus("offline");
      }
    }
  };
  const startPolling = () => {
    if (pollTimer === undefined) {
      void poll();
      pollTimer = setInterval(() => void poll(), pollMs);
    }
  };
  const stopPolling = () => {
    clearInterval(pollTimer);
    pollTimer = undefined;
  };

  const connect = () => {
    if (stopped) return;
    opts.onStatus(attempt === 0 ? "connecting" : "polling");
    const scheme = location.protocol === "https:" ? "wss:" : "ws:";
    socket = create(`${scheme}//${location.host}/api/ws`);
    socket.onopen = () => {
      attempt = 0;
      stopPolling();
      opts.onStatus("live");
    };
    socket.onmessage = (ev: MessageEvent) => {
      const units = parseSnapshot(ev.data);
      if (units) opts.onUnits(units);
    };
    socket.onclose = () => {
      socket = null;
      if (stopped) return;
      startPolling(); // also detects an expired session (401)
      reconnectTimer = setTimeout(connect, backoffMs(attempt++));
    };
  };

  connect();
  return () => {
    stopped = true;
    clearTimeout(reconnectTimer);
    stopPolling();
    socket?.close();
  };
}
