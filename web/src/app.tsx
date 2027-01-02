// SPDX-License-Identifier: Apache-2.0
import { useCallback, useEffect, useState } from "preact/hooks";

import { api } from "./api";
import { Dashboard } from "./components/Dashboard";
import { Diagnostics } from "./components/Diagnostics";
import { Header } from "./components/Header";
import { Login } from "./components/Login";
import { SchedulePage } from "./components/SchedulePage";
import { Settings } from "./components/Settings";
import { Setup } from "./components/Setup";
import { UnitDetail } from "./components/UnitDetail";
import { formatUptime } from "./format";
import { type LiveStatus, startLive } from "./live";
import type { Health, Me, Unit } from "./types";

export type Route =
  | { page: "dashboard" }
  | { page: "unit"; id: number }
  | { page: "settings" }
  | { page: "diagnostics" }
  | { page: "schedule" };

export function parseRoute(hash: string): Route {
  if (hash === "#/settings") return { page: "settings" };
  if (hash === "#/diagnostics") return { page: "diagnostics" };
  if (hash === "#/schedule") return { page: "schedule" };
  const m = /^#\/unit\/(\d+)$/.exec(hash);
  return m ? { page: "unit", id: Number(m[1]) } : { page: "dashboard" };
}

function useRoute(): Route {
  const [route, setRoute] = useState(() => parseRoute(location.hash));
  useEffect(() => {
    const onHash = () => setRoute(parseRoute(location.hash));
    addEventListener("hashchange", onHash);
    return () => removeEventListener("hashchange", onHash);
  }, []);
  return route;
}

export function App() {
  const [me, setMe] = useState<Me | null | undefined>(undefined); // undefined = checking
  const [setupMode, setSetupMode] = useState(false);
  const [accountsExist, setAccountsExist] = useState(false);
  const [units, setUnits] = useState<Unit[] | null>(null);
  const [live, setLive] = useState<LiveStatus>("connecting");
  const [health, setHealth] = useState<Health | null>(null);
  const route = useRoute();

  const signedOut = useCallback(() => {
    setMe(null);
    setUnits(null);
  }, []);

  useEffect(() => {
    // Setup mode first (a new device has no accounts); otherwise the session decides.
    // Not signed in (401) or unreachable: show sign-in, which reports connection problems.
    api
      .setupStatus()
      .then(
        (s) => {
          setAccountsExist(s.accounts_exist);
          return s.mode === "setup";
        },
        () => false,
      )
      .then((setup) => {
        setSetupMode(setup);
        if (setup) setMe(null);
        else api.me().then(setMe, () => setMe(null));
      });
  }, []);

  useEffect(() => {
    if (!me) return undefined;
    api.health().then(setHealth, () => setHealth(null));
    return startLive({ onUnits: setUnits, onStatus: setLive, onUnauthorized: signedOut, fetchUnits: api.units });
  }, [me, signedOut]);

  if (setupMode) return <Setup accountsExist={accountsExist} />;
  if (me === undefined) return <p class="muted center">Loading…</p>;
  if (me === null) return <Login onSignedIn={setMe} />;

  const signOut = async () => {
    try {
      await api.logout();
    } finally {
      signedOut();
    }
  };

  return (
    <>
      <Header me={me} live={live} onSignOut={signOut} />
      <main class="content">
        {route.page === "unit" ? (
          <UnitDetail unit={units?.find((u) => u.id === route.id)} me={me} />
        ) : route.page === "settings" ? (
          <Settings me={me} onSignedOut={signedOut} />
        ) : route.page === "diagnostics" ? (
          <Diagnostics me={me} />
        ) : route.page === "schedule" ? (
          <SchedulePage me={me} units={units} controllerMode={health?.schedule_mode === "controller"} />
        ) : (
          <Dashboard units={units} />
        )}
      </main>
      {health && (
        <footer class="muted small center">
          Firmware {health.firmware} · up {formatUptime(health.uptime_s)} · Wi-Fi {health.rssi} dBm
        </footer>
      )}
    </>
  );
}
