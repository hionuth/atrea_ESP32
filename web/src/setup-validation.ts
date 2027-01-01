// SPDX-License-Identifier: Apache-2.0
// Client-side checks for the setup form: quick feedback only; the device validates again.
import type { SetupRequest, SetupSaved, WifiNetwork } from "./types";

export interface SetupForm {
  ssid: string;
  wifiPassword: string;
  username: string;
  password: string;
  confirm: string;
  hosts: [string, string];
  ports: [string, string];
}

const HOST = /^(?:\d{1,3}(?:\.\d{1,3}){3}|[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)*)$/;

/** True when the admin fields may stay empty (Wi-Fi fallback on a device that was set up). */
export function keepsAccounts(f: SetupForm, accountsExist: boolean): boolean {
  return accountsExist && f.username.trim() === "" && f.password === "" && f.confirm === "";
}

export function validateSetup(f: SetupForm, accountsExist = false): string | null {
  if (f.ssid.trim().length === 0 || f.ssid.length > 32) return "Choose a Wi-Fi network (1 to 32 characters).";
  if (f.wifiPassword.length < 8 || f.wifiPassword.length > 64) return "The Wi-Fi password must have 8 to 64 characters.";
  if (!keepsAccounts(f, accountsExist)) {
    const problem = validateUsername(f.username) ?? validateNewPassword(f.username, f.password, f.confirm);
    if (problem) return problem;
  }
  return validateUnits(f.hosts, f.ports);
}

export function validateUsername(username: string): string | null {
  if (!/^[A-Za-z0-9._-]{1,31}$/.test(username)) return "Username: 1 to 31 letters, digits, '.', '_' or '-'.";
  return null;
}

/** The device's password policy, checked early: 12 to 64 characters, not the user name. */
export function validateNewPassword(username: string, password: string, confirm: string): string | null {
  if (password.length < 12 || password.length > 64) return "The password must have 12 to 64 characters.";
  if (password.toLowerCase() === username.toLowerCase()) return "The password must differ from the username.";
  if (password !== confirm) return "The two passwords don't match.";
  return null;
}

export function validateUnits(hosts: readonly string[], ports: readonly string[]): string | null {
  const trimmed = hosts.map((h) => h.trim());
  if (trimmed.every((h) => h === "")) return "Enter the address of at least one unit.";
  for (let i = 0; i < 2; i++) {
    const host = trimmed[i] ?? "";
    if (host !== "" && !HOST.test(host)) return `Unit ${i + 1}: enter a valid IP address (four numbers separated by dots).`;
    const port = Number(ports[i]);
    if (!Number.isInteger(port) || port < 1 || port > 65535) return `Unit ${i + 1}: the port must be 1 to 65535.`;
  }
  return null;
}

export function toRequest(f: SetupForm): SetupRequest {
  return {
    wifi: { ssid: f.ssid, password: f.wifiPassword },
    admin: { username: f.username.trim(), password: f.password },
    units: [0, 1].map((i) => ({ host: (f.hosts[i] ?? "").trim(), port: Number(f.ports[i]) })),
  };
}

/** The fallback form starts from the saved network and unit addresses; passwords stay empty. */
export function prefillFromSaved(form: SetupForm, saved: SetupSaved): SetupForm {
  const host = (i: number) => saved.units[i]?.host ?? "";
  const port = (i: number) => String(saved.units[i]?.port ?? 502);
  return { ...form, ssid: saved.wifi.ssid, hosts: [host(0), host(1)], ports: [port(0), port(1)] };
}

/** Which network-list entry shows the saved network: itself if a scan found it, else "other". */
export function savedNetworkChoice(networks: WifiNetwork[], ssid: string, other: string): string {
  return networks.some((n) => n.ssid === ssid) ? ssid : other;
}

/** POSIX TZ string, with the device's rules (letters, digits and + - , . / : < >; 1 to 47). */
export function validateTimezone(tz: string): string | null {
  if (!/^[A-Za-z<][A-Za-z0-9+\-,./:<>]{0,46}$/.test(tz))
    return "Time zone: a POSIX TZ string such as EET-2EEST,M3.5.0/3,M10.5.0/4.";
  return null;
}
