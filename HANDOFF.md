# Handoff Context: Dynamic Notch (Quickshell / Hyprland)

> Compact project context, recent work, current WIP, and deferred backlog.
> Updated: `2026-12-11`, `main`, `HEAD = a75e7db` (working tree has uncommitted changes).

---

## 1. What This Is

- **Product:** a Dynamic Island / control center for **Wayland (Hyprland)** built with **Quickshell (QML + JS)** and small POSIX scripts in `scripts/`.
- **Target:** a stationary Arch/CachyOS desktop. Laptop features (battery, Wi-Fi, Bluetooth) are intentionally out of scope.
- **Experimental `native/`:** a C++20 / GLES3 prototype, mostly mocks. Do not touch until the QML shell is stable.
- **Core docs:** `AGENTS.md` (repo map, invariants, IPC), `docs/PANELS.md` (contracts), `docs/KNOWN-ISSUES.md` (deferred work).

---

## 2. Architecture & Critical Invariants

- **State machine (`Island.qml`):** `win.mode` is derived: `"panel"` if `panel !== ""`, else `"dashboard"` if `expanded`, else `"osd"` if `osd !== ""`, else `"compact"`.
- **Notch hiding:** `notchHidden = isGameActive && mode === "compact"`; controlled by `IslandPrefs.hideInGames`.
- **Window geometry:** `PanelWindow.implicitHeight` must stay static (screen height, capped at `Theme.px(660)`). Never bind it to the animated notch height. Click-through uses `mask: Region`.
- **Focus grab:** `HyprlandFocusGrab` is armed with a 180 ms debounce (`grabArmTimer`). Tray menus switch focus to `WlrKeyboardFocus.OnDemand`.
- **Keyboard:** only `dashboard` and `panel` get `WlrKeyboardFocus.Exclusive`; OSDs cannot receive text input.
- **Panel contract:** `host`, `wantsKeyboard`, optional `wantsTextInput`, `implicitHeight <= Theme.px(460)`. Lazy-loaded through `Loader`.
- **Zero-idle CPU:** continuous work (`cava` spectrum, MPRIS progress) uses `activeConsumers` reference counting and must be 0% when hidden.
- **Motion:** `Spring {}` for geometry, cubic fades for opacity/color, enter slower than exit. Do not animate `Shape` tessellation during notch resize.
- **Session lock:** `WlSessionLock` in `LockScreen.qml` owns the ext-session-lock-v1 surface; `Lock.locked` drives it and `LockSurfaceContent.qml` renders per screen. Never destroy a `WlSessionLock` while locked — the compositor stays locked and the session can lock out. Panels still receive `panel === "auth"` cleanup calls, but `"auth"` is not in `validPanels`, so `AuthPanel` is unreachable.
- **Testing:** run with `timeout 15s qs -p .` (or `./scripts/run.sh`), target the test instance with `qs ipc --pid "$PID"`. Open each panel through IPC before claiming it works — panels are lazy and a broken one stays hidden until loaded.

---

## 3. Recently Completed

- Full-perimeter rim glow and 3-state settings selector (`cda336c`).
- Session lock (`a75e7db`, `4989a30`): `LockScreen.qml` (`WlSessionLock`, zero surfaces while unlocked), `LockSurfaceContent.qml` (password field, media card, lrclib lyrics, clock, toasts), `services/Lock.qml` (PAM `login`, avatar/network probes, runtime sentinel), `scripts/locked-start.sh` (crash supervisor with `hyprlock` fallback) and `scripts/systemd/hyprland-tty1.service`.
- P1 performance work: async `FileView` in `Keyboard`/`SysInfo`, lazy `Loader` in `LiveSlotContent`, paused `RollingClock`, clipboard restart guard, lazy backdrop, shared `Clock`.
- Standalone `SettingsWindow.qml` + `services/HyprConf.qml` (10 categories, search, live `hyprctl`, Lua config sync). Still WIP.
- New ILAs: gamepad connect/disconnect, USB drive connect/disconnect (`services/DeviceTypes.qml` `kind: "usb"`, pref `liveUsbOsd`), recording countdown redesign, "recording saved".
- **This pass (uncommitted):**
  - XDG-aware paths in `Wallpapers`, `NotesPanel`, and `HyprConf`; wallpaper URL encoding fixed (`#`, `?`, spaces); wallpaper cache migration from legacy files.
  - Notes storage moved to `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/notes/` with atomic writes and migration.
  - English UI label cleanup (DND, recorder, settings actions, notes).
  - Docs rewritten/updated in English; `docs/KNOWN-ISSUES.md` added; Auth marked deferred.
- **P0 correctness pass (uncommitted):**
  - `TimerPanel` no longer mutates `Timers.mode` on open; it switches to `timer` only on an explicit action, so a paused stopwatch survives opening the panel.
  - `NotesPanel` writes to the path captured when the edit was scheduled (`_pendingSavePath`) and ignores stale `cat` results (`_readTarget`), so switching notes quickly can no longer write one note's text into another.
  - `WallpaperPanel` always claims text input while open (the search field is its focus target) and no longer hijacks ←/→ inside a non-empty query; `Wallpapers` probes once for `zenity`/`kdialog` and shows a hint instead of silently doing nothing.
  - `NotificationsPanel` renders up to two notification-provided `actions` per card.
  - Clear All deliberately has no confirmation and is not tracked as a problem.

---

## 4. Current WIP (do not discard)

- `SettingsWindow.qml` — layout, brightness/fonts, previews, keybinds UI.
- `services/HyprConf.qml` — Hyprland option/keybind sync, XDG path fixes.
- Uncommitted docs and path/translation fixes from the latest pass.
- **Action:** inspect `git status` / `git diff` before starting; coordinate before large edits to `Island.qml`.

---

## 5. Deferred / Known Issues

- **Polkit / sudo askpass (`Auth.qml`, `AuthPanel.qml`) is non-functional.** The prompt never appears. Its automatic polkit-agent registration is disabled so the shell cannot swallow system requests; only the manual FIFO path remains. Use the desktop polkit agent. See `docs/KNOWN-ISSUES.md`.
- **Duo Live Activity (`DuoBubble.qml`) is disabled.** `isDuo` is hard-coded `false`; `setLiveActivityStyle()` forces `inline`.
- **Notes are a placeholder**, not a service. Do not build features on top without extracting one first.
- **Stopwatch is not reachable from the UI.** `Timers` implements `"stopwatch"` mode with laps, and `LiveActivity`/`LiveSlotContent` render it, but no panel calls `Timers.setMode("stopwatch")`. `TimerPanel` is timer-only; finish the stopwatch UI or hide the mode entirely.
- **Duo preference key must stay** for backward compatibility with existing `preferences.json`.

---

## 6. Backlog (priority order)

### P0 — correctness/data loss

**Empty.** The previous P0 items were resolved in the P0 correctness pass (see §3). Add a new entry here only for a real data-loss/correctness bug.

### P1 — performance/memory

- Re-check idle CPU after Live Activity changes; no 60 Hz timers, no permanent full-screen surfaces.
- `Media`: verify pause grace/hand-off when a player disappears.
- Avoid duplicate startup work between `SettingsPanel` and `SettingsWindow`.

### P2 — UX / unfinished features

- Finish `SettingsWindow.qml` (brightness via `ddcutil`/`brightnessctl`, font previews, keybind editing).
- Notification center: keyboard navigation, actions, confirmations.
- Wallpaper panel: folder chips, horizontal wheel scroll, empty states.
- Mixer: split list scroll from volume, default input selection.
- Weather: loading/error/refresh states.
- Global: `Alt+Left` back navigation in all panels; don't steal `Tab` in text fields.
- Decide the fate of Duo: finish or remove the UI entry.

### P3 — architecture/portability

- Decompose `Island.qml` (`OsdOverlay`, `DashboardTopRow`, `DockBar`, `SystemTrayRow`, `PanelHost`, `HyprState`).
- Centralize motion tokens and OSD specs; add reduced-motion support.
- Remove remaining personal assumptions; verify graceful degradation without optional tools.
- Keep `AGENTS.md`, `docs/PANELS.md`, and README in sync with the tree.

---

## 7. Persistence Paths

| Purpose | Path |
|---|---|
| Preferences | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/preferences.json` |
| Pins | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/pins.json` |
| Hyprland overrides | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/hyprland-settings.json` |
| Launcher usage | `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/launcher-usage.json` |
| Notes | `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/notes/` |
| Weather cache | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/weather/` |
| Clipboard thumbs | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/cliphist-thumbs/` |
| Wallpaper state | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/wallpaper` + `wallpaper-dir` |
| Recordings | `${XDG_VIDEOS_DIR:-$(xdg-user-dir VIDEOS || ~/Videos)}/Recordings` |
| Lock sentinel | `$XDG_RUNTIME_DIR/dynamic-notch-lock-active` (runtime only; present while locked) |

Legacy wallpaper files (`~/.cache/dynamic-notch-wallpaper`, `~/.cache/dynamic-notch-walldir`) are read once for migration only.

---

## 8. Where to Start

1. `git status` / `git diff` — understand the uncommitted WIP.
2. Read `AGENTS.md`, `docs/PANELS.md`, `docs/KNOWN-ISSUES.md`.
3. Pick one item from P2 (P0 is empty); avoid unrelated refactors of `Island.qml`.
4. Verify with `timeout 15s qs -p .`, IPC calls, `grim`, and idle CPU measurement.
5. Update docs and the README feature list when behavior changes.
