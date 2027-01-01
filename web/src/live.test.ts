// SPDX-License-Identifier: Apache-2.0
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

import { backoffMs, type LiveStatus, parseSnapshot, startLive } from "./live";
import { makeUnit } from "./test-fixtures";

class FakeSocket {
  onopen: (() => void) | null = null;
  onmessage: ((ev: { data: unknown }) => void) | null = null;
  onclose: (() => void) | null = null;
  closed = false;
  constructor(readonly url: string) {}
  close() {
    this.closed = true;
  }
}

beforeEach(() => {
  vi.useFakeTimers();
  vi.stubGlobal("location", { protocol: "https:", host: "atrea.local" });
});
afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
});

function setup(fetchUnits = vi.fn().mockResolvedValue([makeUnit()])) {
  const sockets: FakeSocket[] = [];
  const statuses: LiveStatus[] = [];
  const onUnits = vi.fn();
  const onUnauthorized = vi.fn();
  const stop = startLive({
    onUnits,
    onStatus: (s) => statuses.push(s),
    onUnauthorized,
    fetchUnits,
    createSocket: (url) => {
      const s = new FakeSocket(url);
      sockets.push(s);
      return s as unknown as WebSocket;
    },
    pollMs: 20_000,
  });
  return { sockets, statuses, onUnits, onUnauthorized, stop, fetchUnits };
}

describe("parseSnapshot", () => {
  it("accepts snapshots only", () => {
    expect(parseSnapshot(JSON.stringify({ type: "snapshot", units: [] }))).toEqual([]);
    expect(parseSnapshot(JSON.stringify({ type: "delta" }))).toBeNull();
    expect(parseSnapshot("not json")).toBeNull();
    expect(parseSnapshot(42)).toBeNull();
  });
});

describe("startLive", () => {
  it("connects to wss on the same host and delivers snapshots", () => {
    const t = setup();
    expect(t.sockets[0]?.url).toBe("wss://atrea.local/api/ws");
    t.sockets[0]?.onopen?.();
    expect(t.statuses.at(-1)).toBe("live");
    t.sockets[0]?.onmessage?.({ data: JSON.stringify({ type: "snapshot", units: [makeUnit()] }) });
    expect(t.onUnits).toHaveBeenCalledWith([makeUnit()]);
    t.stop();
    expect(t.sockets[0]?.closed).toBe(true);
  });

  it("polls while disconnected and reconnects with backoff", async () => {
    const t = setup();
    t.sockets[0]?.onopen?.();
    t.sockets[0]?.onclose?.();
    await vi.advanceTimersByTimeAsync(0);
    expect(t.fetchUnits).toHaveBeenCalledTimes(1);
    expect(t.statuses.at(-1)).toBe("polling");
    await vi.advanceTimersByTimeAsync(backoffMs(0));
    expect(t.sockets).toHaveLength(2);
    t.sockets[1]?.onopen?.();
    await vi.advanceTimersByTimeAsync(60_000);
    expect(t.fetchUnits).toHaveBeenCalledTimes(1); // polling stopped once live again
    t.stop();
  });

  it("reports an expired session", async () => {
    const t = setup(vi.fn().mockRejectedValue({ status: 401 }));
    t.sockets[0]?.onclose?.();
    await vi.advanceTimersByTimeAsync(0);
    expect(t.onUnauthorized).toHaveBeenCalled();
    t.stop();
  });

  it("reports offline when polling fails", async () => {
    const t = setup(vi.fn().mockRejectedValue(new Error("network")));
    t.sockets[0]?.onclose?.();
    await vi.advanceTimersByTimeAsync(0);
    expect(t.statuses.at(-1)).toBe("offline");
    t.stop();
  });

  it("caps the backoff", () => {
    expect(backoffMs(0)).toBe(1000);
    expect(backoffMs(3)).toBe(8000);
    expect(backoffMs(20)).toBe(30_000);
  });
});
