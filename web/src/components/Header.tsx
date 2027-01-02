// SPDX-License-Identifier: Apache-2.0
import type { LiveStatus } from "../live";
import type { Me } from "../types";

const LIVE_LABEL: Record<LiveStatus, string> = {
  connecting: "Connecting",
  live: "Live",
  polling: "Reconnecting",
  offline: "Controller offline",
};

export function Header({ me, live, onSignOut }: { me: Me; live: LiveStatus; onSignOut: () => void }) {
  return (
    <header class="topbar">
      <a class="brand" href="#/">
        Atrea
      </a>
      <span class={`live live-${live}`} title="Data connection">
        <span class="dot" aria-hidden="true" />
        {LIVE_LABEL[live]}
      </span>
      <span class="spacer" />
      <a class="user" href="#/schedule">
        Schedule
      </a>
      <a class="user" href="#/settings" title={`Signed in as ${me.username}`}>
        Settings
      </a>
      <button class="link" onClick={onSignOut}>
        Sign out
      </button>
    </header>
  );
}
