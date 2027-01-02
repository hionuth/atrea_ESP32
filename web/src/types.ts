// SPDX-License-Identifier: Apache-2.0
// Shapes of the device API responses (docs/06-web-api-and-ui.md).

export type ControlSource = "manual" | "schedule" | "temporary";

export interface Control {
  sources: { power: ControlSource; mode: ControlSource; temperature: ControlSource; zone: ControlSource };
  power: number;
  mode: string;
  temperature: number;
  zone: string;
}

export interface Sensors {
  outdoor: number | null;
  supply: number | null;
  extract: number | null;
  exhaust: number | null;
  indoor: number | null;
  outdoor_average: number | null;
}

export interface Alarm {
  id: string;
  severity: "alarm" | "warning";
  description: string;
}

export interface Unit {
  id: number;
  name: string;
  enabled: boolean;
  online: boolean;
  last_error: string;
  age_s: number | null;
  stale: boolean;
  control: Control | null;
  sensors: Sensors;
  season: "heating" | "non-heating" | null;
  airflow: { supply_requested: number; extract_requested: number; supply_actual: number; extract_actual: number };
  outputs: { m1_mv: number; m2_mv: number; heating: boolean };
  config: {
    fan_control: string | null;
    bypass_fitted: boolean;
    circulation_damper: boolean;
    filter_period_days: number;
  };
  /** What an admin may change now (M4); null until the unit's configuration is read. */
  controls: UnitControls | null;
  /** The unit's address, for the link to its own web interface (where the programme is edited). */
  host: string;
  /** Mode A (M6): this controller runs the unit's weekly programme. */
  controller_schedule: boolean;
  /** Seconds until a timed change is handed back to the schedule (M5); null = none. */
  overrides: { power: number | null; mode: number | null };
  /** Unit clock minus the controller's time, in seconds; null if unknown. */
  clock_drift_s: number | null;
  alarms: Alarm[];
  clock: string | null;
}

export interface UnitControls {
  enabled: boolean; // the admin's "Allow control" setting
  power: { kind: "percent"; min: number; max: number } | { kind: "levels"; max: number } | null;
  modes: string[];
}

export type JobState = "running" | "succeeded" | "failed" | "rejected";

export interface Job {
  id: number;
  state: JobState;
  action: string;
  value: number;
  previous: number;
  reason: string;
  user: string;
}

export interface AuditEntry {
  time: number | null;
  uptime_s: number;
  user: string;
  unit: number;
  action: string;
  parameter?: "power" | "mode";
  value: number;
  previous: number;
  result: JobState;
}

export interface Me {
  username: string;
  role: "admin" | "viewer";
}

export interface Health {
  firmware: string;
  idf: string;
  uptime_s: number;
  free_heap: number;
  min_free_heap: number;
  rssi: number;
  time_synced: boolean;
  schedule_mode: "unit" | "controller";
}

export interface WifiNetwork {
  ssid: string;
  rssi: number;
  open: boolean;
}

export interface SetupRequest {
  wifi: { ssid: string; password: string };
  admin: { username: string; password: string };
  units: { host: string; port: number }[];
}

/** Stored settings offered on the Wi-Fi fallback form (no passwords, no user names). */
export interface SetupSaved {
  wifi: { ssid: string };
  units: { host: string; port: number }[];
}

export interface SetupConfirmation {
  state: "idle" | "waiting" | "confirmed" | "expired";
  remaining_s: number;
  ssid: string;
}

export interface Snapshot {
  type: "snapshot";
  units: Unit[];
}

export type Role = "admin" | "viewer";

export interface UserEntry {
  username: string;
  role: Role;
}

/** Device settings an admin can see (GET /api/config); never includes the Wi-Fi password. */
export interface DeviceConfig {
  wifi: { ssid: string };
  units: { host: string; port: number }[];
  timezone: string;
  control_enabled: boolean;
  schedule_mode: "unit" | "controller";
}

/** GET /api/diag (admin). */
export interface Diagnostics {
  firmware: string;
  build: string;
  partition: string;
  reset_reason: string;
  uptime_s: number;
  free_heap: number;
  min_free_heap: number;
  largest_free_block: number;
  tasks: number;
  rssi: number;
  ip: string | null;
  time_synced: boolean;
  crash: null | {
    task: string;
    pc: string;
    backtrace: string[];
    backtrace_complete: boolean;
    size: number;
  };
}

/** GET /api/tls (admin): the certificate the controller serves. */
export interface CertificateInfo {
  subject: string;
  issuer: string;
  self_signed: boolean;
  not_before: string;
  not_after: string;
  names: string;
  fingerprint: string;
}

/** Mode A programmes (M6). A switch point is ["HH:MM", power, mode number]. */
export type SwitchPoint = [string, number, number];
export type WeekProgram = SwitchPoint[][]; // 7 days, Monday first

export interface PointStatus {
  weekday: number; // 0 = Monday
  time: string;
  power: number;
  mode: number;
}

export interface UnitScheduleStatus {
  running: boolean;
  waiting: string;
  season: "heating" | "non-heating" | null;
  active: PointStatus | null;
  next: PointStatus | null;
  override: "external" | "app" | null;
  override_s: number;
}

export interface UnitSchedule {
  enabled: boolean;
  programs: { heating: WeekProgram; "non-heating": WeekProgram };
  status?: UnitScheduleStatus;
}

export interface ScheduleConfig {
  season_source: "unit" | "manual" | "dates";
  manual_season: "heating" | "non-heating";
  heating_from: string; // MM-DD
  heating_to: string;
  units: UnitSchedule[];
}
