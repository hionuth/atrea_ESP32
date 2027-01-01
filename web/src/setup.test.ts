// SPDX-License-Identifier: Apache-2.0
import { describe, expect, it } from "vitest";

import {
  keepsAccounts,
  prefillFromSaved,
  savedNetworkChoice,
  type SetupForm,
  toRequest,
  validateNewPassword,
  validateSetup,
  validateTimezone,
  validateUnits,
  validateUsername,
} from "./setup-validation";

const valid: SetupForm = {
  ssid: "HomeWiFi",
  wifiPassword: "wifi-pass-123",
  username: "admin",
  password: "correct horse battery",
  confirm: "correct horse battery",
  hosts: ["192.0.2.10", ""],
  ports: ["502", "502"],
};

describe("validateSetup", () => {
  it("accepts a complete form", () => {
    expect(validateSetup(valid)).toBeNull();
  });
  it.each<[Partial<SetupForm>, RegExp]>([
    [{ ssid: "" }, /Wi-Fi network/],
    [{ wifiPassword: "short" }, /Wi-Fi password/],
    [{ username: "bad user" }, /Username/],
    [{ password: "short", confirm: "short" }, /12 to 64/],
    [{ username: "administrator1", password: "ADMINISTRATOR1", confirm: "ADMINISTRATOR1" }, /differ/],
    [{ confirm: "something else!" }, /don't match/],
    [{ hosts: ["", ""] }, /at least one unit/],
    [{ hosts: ["not a host!", ""] }, /Unit 1/],
    [{ ports: ["502", "70000"] }, /Unit 2: the port/],
  ])("rejects %o", (change, message) => {
    expect(validateSetup({ ...valid, ...change })).toMatch(message);
  });
});

describe("Wi-Fi fallback", () => {
  const noAdmin = { ...valid, username: "", password: "", confirm: "" };
  it("allows empty admin fields only when accounts exist", () => {
    expect(validateSetup(noAdmin)).toMatch(/Username/);
    expect(validateSetup(noAdmin, true)).toBeNull();
    expect(keepsAccounts(noAdmin, true)).toBe(true);
    expect(keepsAccounts(noAdmin, false)).toBe(false);
  });
  it("still checks admin fields that are partly filled in", () => {
    expect(validateSetup({ ...noAdmin, username: "admin" }, true)).toMatch(/12 to 64/);
  });
  it("sends empty admin fields to keep the accounts", () => {
    expect(toRequest(noAdmin).admin).toEqual({ username: "", password: "" });
  });
});

describe("toRequest", () => {
  it("builds the device request", () => {
    expect(toRequest({ ...valid, hosts: [" 192.0.2.10 ", "192.0.2.11"], ports: ["502", "5021"] })).toEqual({
      wifi: { ssid: "HomeWiFi", password: "wifi-pass-123" },
      admin: { username: "admin", password: "correct horse battery" },
      units: [
        { host: "192.0.2.10", port: 502 },
        { host: "192.0.2.11", port: 5021 },
      ],
    });
  });
});

describe("Wi-Fi fallback prefill", () => {
  const empty: SetupForm = { ...valid, ssid: "", wifiPassword: "", username: "", password: "", confirm: "" };
  const saved = { wifi: { ssid: "HomeWiFi" }, units: [{ host: "192.0.2.10", port: 5020 }, { host: "", port: 502 }] };

  it("fills the network and units but never a password or user name", () => {
    const form = prefillFromSaved(empty, saved);
    expect(form.ssid).toBe("HomeWiFi");
    expect(form.hosts).toEqual(["192.0.2.10", ""]);
    expect(form.ports).toEqual(["5020", "502"]);
    expect(form.wifiPassword).toBe("");
    expect(form.username).toBe("");
    expect(form.password).toBe("");
  });

  it("selects the saved network when a scan finds it, else offers it as another network", () => {
    const found = [{ ssid: "HomeWiFi", rssi: -50, open: false }];
    expect(savedNetworkChoice(found, "HomeWiFi", "other")).toBe("HomeWiFi");
    expect(savedNetworkChoice([], "HomeWiFi", "other")).toBe("other");
  });
});

describe("settings validation", () => {
  it("checks new passwords like the device does", () => {
    expect(validateNewPassword("guest", "short", "short")).toMatch(/12 to 64/);
    expect(validateNewPassword("guest-account", "GUEST-ACCOUNT", "GUEST-ACCOUNT")).toMatch(/differ/);
    expect(validateNewPassword("guest", "long enough phrase", "long enough phrasE")).toMatch(/match/);
    expect(validateNewPassword("guest", "long enough phrase", "long enough phrase")).toBeNull();
  });

  it("checks user names and unit addresses", () => {
    expect(validateUsername("bad name")).not.toBeNull();
    expect(validateUsername("kid.2")).toBeNull();
    expect(validateUnits(["", ""], ["502", "502"])).toMatch(/at least one/);
    expect(validateUnits(["192.0.2.10", ""], ["70000", "502"])).toMatch(/port/);
    expect(validateUnits(["192.0.2.10", "unit2.lan"], ["502", "5021"])).toBeNull();
  });
});

describe("time zone", () => {
  it("accepts POSIX TZ strings like the device", () => {
    expect(validateTimezone("EET-2EEST,M3.5.0/3,M10.5.0/4")).toBeNull();
    expect(validateTimezone("<+0330>-3:30")).toBeNull();
    expect(validateTimezone("Europe/Bucharest x")).not.toBeNull();
    expect(validateTimezone("1UTC")).not.toBeNull();
    expect(validateTimezone("")).not.toBeNull();
  });
});
