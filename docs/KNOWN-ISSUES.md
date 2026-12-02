# Known Issues & Deferred Work

This file is the single place for features that are intentionally parked. Do not advertise them in the README, and do not "fix" them as part of unrelated work.

## 1. Polkit / sudo askpass (`Auth.qml`, `AuthPanel.qml`) — DEFERRED

**Status:** non-functional. The authentication prompt never appears in practice, so the feature is shelved.

- The automatic `PolkitAgent` registration has been **removed from `Auth.qml`**. Previously the shell could register as a polkit agent, swallow requests, and never show the prompt. The shell must not intercept polkit requests while this feature is broken.
- `AuthPanel.qml` and the manual FIFO/`IslandIpc.askpass` path remain only as a future reference; treat them as unsupported.
- Do not recommend `SUDO_ASKPASS` / `scripts/sudo-askpass.sh` in user-facing docs.
- If a polkit prompt is needed, use the desktop's normal polkit agent (for example `hyprpolkitagent`).
- Revisit only with a clean-room test on a machine that has no other polkit agent, and verify that the prompt actually appears before re-enabling registration.

## 2. Duo Live Activity (`DuoBubble.qml`) — DEFERRED

**Status:** disabled. `LiveWing.isDuo` is hard-coded to `false` and `IslandPrefs.setLiveActivityStyle()` forces `"inline"`.

- The settings UI still mentions the mode; treat it as a placeholder until the bubble geometry, focus, and multi-monitor behavior are verified.
- Do not remove the preference key: existing `preferences.json` files may contain it.

## 3. Notes — placeholder

**Status:** intentionally minimal.

- Notes remain a panel-local placeholder, not a service. `panels/NotesPanel.qml` owns list/read/save.
- Storage now follows `$XDG_STATE_HOME/dynamic-notch/notes/` (fallback `~/.local/state/...`) and writes atomically.
- There is no quick-capture UI, no search, and no cross-panel API. Do not build features on top of Notes without extracting a service first.

## 4. Optional runtime dependencies

The shell must degrade gracefully when these are missing:

- `cava` — media spectrum is absent, the rest of the Media Live Activity still works.
- `cliphist` — clipboard history is empty; no crash.
- `gpu-screen-recorder` — recorder panel reports "not installed".
- `hyprsunset` — Night Light toggle is unavailable.
- `grim` / `slurp` — screenshot actions fail quietly and report an error.
- `awww` / `swww` / `hyprpaper` — wallpaper switching is a no-op (wallpaper selection still persists).
- `udevadm` — the Gamepad and USB Drive ILAs are silently disabled (`available = false`).

## 5. USB Drive ILA — physical connect/disconnect only

**Status:** works for hot-plug events; intentionally narrow.

- The ILA is driven by udev `add`/`remove` events for USB block devices. `change` events are ignored, so inserting a card into an already-connected reader (media change) does not announce anything.
- Only devices attached over USB (`ID_BUS=usb`) are reported; SATA/NVMe/eMMC drives never trigger it.
- Empty card readers (media size `0`) and USB optical drives are filtered out.
- Mount state is not tracked, so the ILA cannot offer an "open" or "eject" action.
