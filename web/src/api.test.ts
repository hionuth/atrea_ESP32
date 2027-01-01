// SPDX-License-Identifier: Apache-2.0
import { afterEach, describe, expect, it, vi } from "vitest";

import { api, ApiError } from "./api";

function respond(status: number, body?: unknown, headers: Record<string, string> = {}) {
  return vi.fn().mockResolvedValue(
    new Response(body === undefined ? null : JSON.stringify(body), { status, headers }),
  );
}

afterEach(() => vi.unstubAllGlobals());

describe("api", () => {
  it("sends the CSRF header and JSON body on login", async () => {
    const fetchMock = respond(200, { username: "admin", role: "admin" });
    vi.stubGlobal("fetch", fetchMock);
    await expect(api.login("admin", "secret phrase")).resolves.toEqual({ username: "admin", role: "admin" });
    const [path, init] = fetchMock.mock.calls[0] as [string, RequestInit];
    expect(path).toBe("/api/auth/login");
    expect(init.method).toBe("POST");
    expect(init.credentials).toBe("same-origin");
    expect(init.headers).toMatchObject({ "X-Requested-With": "atrea-ui", "Content-Type": "application/json" });
    expect(JSON.parse(init.body as string)).toEqual({ username: "admin", password: "secret phrase" });
  });

  it("turns problem+json into ApiError with Retry-After", async () => {
    vi.stubGlobal("fetch", respond(429, { title: "Too many failed sign-in attempts", detail: "Try again later." }, { "Retry-After": "8" }));
    const err = await api.login("a", "b").catch((e: unknown) => e);
    expect(err).toBeInstanceOf(ApiError);
    expect((err as ApiError).status).toBe(429);
    expect((err as ApiError).retryAfterS).toBe(8);
    expect((err as ApiError).message).toBe("Try again later.");
  });

  it("handles 204 and unwraps the units list", async () => {
    vi.stubGlobal("fetch", respond(204));
    await expect(api.logout()).resolves.toBeUndefined();
    vi.stubGlobal("fetch", respond(200, { units: [{ id: 1 }] }));
    await expect(api.units()).resolves.toEqual([{ id: 1 }]);
  });

  it("keeps the status text when the error body isn't JSON", async () => {
    vi.stubGlobal("fetch", vi.fn().mockResolvedValue(new Response("oops", { status: 500, statusText: "Server Error" })));
    const err = (await api.me().catch((e: unknown) => e)) as ApiError;
    expect(err.status).toBe(500);
    expect(err.message).toBe("Server Error");
  });
});
