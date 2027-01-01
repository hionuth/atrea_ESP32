// SPDX-License-Identifier: Apache-2.0
// Thin client for the device's REST API. Same-origin only; the session cookie is HttpOnly.
import type {
  DeviceConfig,
  Health,
  Me,
  Role,
  SetupConfirmation,
  SetupRequest,
  SetupSaved,
  Unit,
  UserEntry,
  WifiNetwork,
} from "./types";

export class ApiError extends Error {
  constructor(
    readonly status: number,
    message: string,
    readonly retryAfterS?: number,
  ) {
    super(message);
    this.name = "ApiError";
  }
}

// The device requires this header on every state-changing request (CSRF defence).
const CSRF_HEADER = { "X-Requested-With": "atrea-ui" };

async function request<T>(method: string, path: string, body?: unknown): Promise<T> {
  const init: RequestInit = { method, credentials: "same-origin", headers: { ...CSRF_HEADER } };
  if (body !== undefined) {
    init.headers = { ...CSRF_HEADER, "Content-Type": "application/json" };
    init.body = JSON.stringify(body);
  }
  const res = await fetch(path, init);
  if (!res.ok) {
    let title = res.statusText;
    try {
      const problem = (await res.json()) as { title?: string; detail?: string };
      title = problem.detail ?? problem.title ?? title;
    } catch {
      // not JSON: keep the status text
    }
    const retry = Number(res.headers.get("Retry-After"));
    throw new ApiError(res.status, title, Number.isFinite(retry) && retry > 0 ? retry : undefined);
  }
  return res.status === 204 ? (undefined as T) : ((await res.json()) as T);
}

export const api = {
  login: (username: string, password: string) =>
    request<Me>("POST", "/api/auth/login", { username, password }),
  logout: () => request<undefined>("POST", "/api/auth/logout"),
  me: () => request<Me>("GET", "/api/me"),
  units: async () => (await request<{ units: Unit[] }>("GET", "/api/units")).units,
  health: () => request<Health>("GET", "/api/health"),
  setupStatus: () => request<{ mode: "setup" | "normal"; accounts_exist: boolean }>("GET", "/api/setup/status"),
  networks: async () => (await request<{ networks: WifiNetwork[] }>("GET", "/api/setup/networks")).networks,
  setup: (body: SetupRequest) => request<SetupConfirmation>("POST", "/api/setup", body),
  setupSaved: () => request<SetupSaved>("GET", "/api/setup/saved"),
  setupConfirmation: () => request<SetupConfirmation>("GET", "/api/setup/confirmation"),
  users: async () => (await request<{ users: UserEntry[] }>("GET", "/api/users")).users,
  addUser: (username: string, password: string, role: Role) =>
    request<UserEntry>("POST", "/api/users", { username, password, role }),
  deleteUser: (username: string) => request<undefined>("DELETE", `/api/users/${encodeURIComponent(username)}`),
  resetPassword: (username: string, password: string) =>
    request<undefined>("PUT", `/api/users/${encodeURIComponent(username)}/password`, { password }),
  changeOwnPassword: (current: string, next: string) =>
    request<undefined>("PUT", "/api/users/me/password", { current, new: next }),
  config: () => request<DeviceConfig>("GET", "/api/config"),
  saveUnits: (units: { host: string; port: number }[]) =>
    request<{ restart_in_s: number }>("PUT", "/api/config", { units }),
};
