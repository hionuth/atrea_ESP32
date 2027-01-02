// SPDX-License-Identifier: Apache-2.0
// Thin client for the device's REST API. Same-origin only; the session cookie is HttpOnly.
import type {
  AuditEntry,
  CertificateInfo,
  DeviceConfig,
  Diagnostics,
  Health,
  Job,
  Me,
  Role,
  ScheduleConfig,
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

/** Result of a firmware upload: the controller restarts into `version` a few seconds later. */
export interface FirmwareUploaded {
  version: string;
  restart_in_s: number;
}

/**
 * Uploads a signed firmware image. XMLHttpRequest rather than fetch, because only it reports
 * upload progress; same-origin, with the session cookie and the CSRF header like `request`.
 */
export function uploadFirmware(
  file: Blob,
  allowDowngrade: boolean,
  onProgress: (fraction: number) => void,
): Promise<FirmwareUploaded> {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", `/api/ota${allowDowngrade ? "?allow_downgrade=1" : ""}`);
    xhr.setRequestHeader("X-Requested-With", "atrea-ui");
    xhr.setRequestHeader("Content-Type", "application/octet-stream");
    xhr.upload.onprogress = (e) => {
      if (e.lengthComputable) onProgress(e.loaded / e.total);
    };
    xhr.onload = () => {
      let body: { title?: string; detail?: string } & Partial<FirmwareUploaded> = {};
      try {
        body = JSON.parse(xhr.responseText) as typeof body;
      } catch {
        // not JSON
      }
      if (xhr.status === 200 && typeof body.version === "string") {
        resolve({ version: body.version, restart_in_s: body.restart_in_s ?? 3 });
      } else {
        reject(new ApiError(xhr.status, body.detail ?? body.title ?? `HTTP ${xhr.status}`));
      }
    };
    xhr.onerror = () => reject(new ApiError(0, "The upload was interrupted."));
    xhr.send(file);
  });
}

export interface ControlReply {
  job_id: number | null;
  state?: string;
  reason?: string;
}

function withDuration<T extends object>(body: T, durationMin: number): T & { duration_min?: number } {
  return durationMin > 0 ? { ...body, duration_min: durationMin } : body;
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
  saveSettings: (
    units: { host: string; port: number }[],
    timezone: string,
    controlEnabled: boolean,
    scheduleMode?: "unit" | "controller",
  ) =>
    request<{ restart_in_s: number }>("PUT", "/api/config", {
      units,
      timezone,
      control_enabled: controlEnabled,
      ...(scheduleMode ? { schedule_mode: scheduleMode } : {}),
    }),
  exportConfig: () => request<Record<string, unknown>>("GET", "/api/config/export"),
  importConfig: (config: unknown) => request<{ restart_in_s: number }>("POST", "/api/config/import", config),
  diagnostics: () => request<Diagnostics>("GET", "/api/diag"),
  logs: async () => {
    const res = await fetch("/api/diag/logs", { credentials: "same-origin" });
    if (!res.ok) throw new ApiError(res.status, res.statusText);
    return res.text();
  },
  eraseCrash: () => request<undefined>("DELETE", "/api/diag/coredump"),
  certificate: () => request<CertificateInfo>("GET", "/api/tls"),
  /** Control (M4). 202 gives a job to follow; 200 (job_id null) means nothing needed changing. */
  /** `durationMin` 0: until the schedule's next step (the unit's own rule). */
  setPower: (unitId: number, value: number, durationMin = 0) =>
    request<ControlReply>("POST", `/api/units/${unitId}/power`, withDuration({ value }, durationMin)),
  setMode: (unitId: number, value: string, durationMin = 0) =>
    request<ControlReply>("POST", `/api/units/${unitId}/mode`, withDuration({ value }, durationMin)),
  setSource: (unitId: number, parameter: "power" | "mode", source: "manual" | "schedule") =>
    request<ControlReply>("POST", `/api/units/${unitId}/control-source`, { parameter, source }),
  resetFilter: (unitId: number) => request<ControlReply>("POST", `/api/units/${unitId}/filter-reset`, {}),
  resetAlarms: (unitId: number) => request<ControlReply>("POST", `/api/units/${unitId}/alarm-reset`, {}),
  job: (id: number) => request<Job>("GET", `/api/jobs/${id}`),
  schedule: () => request<ScheduleConfig>("GET", "/api/schedule"),
  saveSchedule: (config: ScheduleConfig) => {
    // Send only what the controller stores (not the status).
    const body = { ...config, units: config.units.map((u) => ({ enabled: u.enabled, programs: u.programs })) };
    return request<ScheduleConfig>("PUT", "/api/schedule", body);
  },
  audit: async () => (await request<{ entries: AuditEntry[] }>("GET", "/api/audit")).entries,
  restoreSelfSigned: () => request<{ restart_in_s: number }>("DELETE", "/api/tls/certificate"),
};

/** Offers `text` as a file download (no server round trip; CSP-safe blob URL). */
export function downloadText(filename: string, text: string, type = "application/json") {
  const url = URL.createObjectURL(new Blob([text], { type }));
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
