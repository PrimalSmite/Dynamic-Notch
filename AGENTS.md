# AGENTS.md — Dynamic Notch (Quickshell) Handoff Guide

This file gives AI coding agents and developers the context needed to work on **Dynamic Notch** without breaking its architecture.

---

## 1. Project Overview

**Dynamic Notch** is a Dynamic Island / Control Center shell for **Wayland (Hyprland)**, built with QML/Qt Quick on **[Quickshell](https://outfoxxed.me/quickshell/)**.

- **Target setup:** a stationary desktop PC running Hyprland. Laptop features (battery, Wi-Fi, Bluetooth widgets) are intentionally out of scope.
- **Stack:** QML + JavaScript (`Quickshell`, `Quickshell.Wayland`, `Quickshell.Hyprland`, `Quickshell.Io`, `Quickshell.Services.*`) plus small POSIX shell scripts in `scripts/`.
- **Experimental subproject (`native/`):** a standalone C++20 / Wayland Layer-Shell / OpenGL ES 3.0 prototype backed by `MockServices`. It is **not** the active shell. Do not work on it unless explicitly asked.
- **Documentation language:** English. Keep UI strings, comments, and docs in English. Russian keyboard letters used as shortcut aliases (for example `"с"` for `C`) and Russian weather aliases are data, not UI copy — keep them.

---

## 2. Repository Map

```text
.
├── shell.qml                   # ShellRoot: wallpaper Background windows, Island per screen, lazy SettingsWindow, LockScreen
├── Island.qml                  # Core window, state machine, focus grab, Live Wings, OSDs, dashboard, panel Loader
├── LockScreen.qml              # WlSessionLock host (ext-session-lock-v1); zero surfaces while unlocked
├── LockSurfaceContent.qml      # Per-screen lock UI: password field, media, lyrics, clock, toasts
├── SettingsWindow.qml          # Standalone Hyprland/system settings app (FloatingWindow)
├── services/                   # 29 QML singletons (pragma Singleton, import qs.services)
│   ├── Apps.qml                # DesktopEntries search, launch-frequency scoring, pinned apps
│   ├── Audio.qml               # PipeWire default sink/source, volume/mute, mic privacy detection
│   ├── Auth.qml                # DEFERRED: polkit registration disabled; manual FIFO only (see KNOWN-ISSUES)
│   ├── Brightness.qml          # Shared brightness controller (brightnessctl + cached DDC/CI buses)
│   ├── Calculator.qml          # Engineering math engine (trig, logs, factorials, history)
│   ├── Calls.qml               # Call state tracker, persistent Call ILA/LA state, Unix socket action bridge
│   ├── Clipboard.qml           # cliphist watcher/history + thumbnail cache trigger
│   ├── Clock.qml               # Shared clock tick (one timer for all consumers)
│   ├── CpuProfile.qml          # CPU power profile controller (power-profiles-daemon via UPower)
│   ├── Devices.qml             # Unified udev hotplug device tracker (zero idle CPU)
│   ├── DeviceTypes.qml         # Declarative pluggable device type registry (gamepad, usb, ...)
│   ├── FileSearch.qml          # Asynchronous $HOME file search (fd/find) with open & open-folder actions
│   ├── HyprConf.qml            # Hyprland options, monitors, keybinds, persistence/sync to Lua config
│   ├── IslandIpc.qml           # IpcHandler { target: "island" } for keybinds and external scripts
│   ├── IslandPrefs.qml         # Persistent preferences (XDG config)
│   ├── Keyboard.qml            # Hyprland keyboard layout, submap, Caps Lock polling
│   ├── LiveActivity.qml        # Priority queue for Live Wings + external IPC task slot
│   ├── Lock.qml                # Session lock state, PAM auth, avatar/network probes, lrclib lyrics
│   ├── Media.qml               # MPRIS tracking, title/art cleanup, lazy progress polling
│   ├── Notifs.qml              # Notification daemon, DND, unread tracking, auto-read on focus
│   ├── Paths.qml               # Shared XDG base directories, /proc hostname, URL encoding
│   ├── Recorder.qml            # gpu-screen-recorder wrapper, countdown, region/screen, recent files
│   ├── Spectrum.qml            # Lazy 4-band cava spectrum (only while visible and playing)
│   ├── SysInfo.qml             # /proc deltas, memory, disk, temperature, network, top processes
│   ├── SysToggles.qml          # Night Light, Keep Awake, Game Mode, screenshots
│   ├── Theme.qml               # Design tokens: px(), fonts, spring constants, colors
│   ├── Timers.qml              # Countdown timer + stopwatch with laps
│   ├── Wallpapers.qml          # XDG-aware wallpaper scanner, selection, awww/swww/hyprpaper apply
│   └── Weather.qml             # Open-Meteo forecast, geocoding, IP geolocation, cache
├── components/                 # 19 shared QML components (import qs.components)
│   ├── AudioWave.qml           # 4-band Spectrum visualizer
│   ├── Bar.qml                 # Progress bar / interactive slider
│   ├── Caret.qml               # Animated text caret
│   ├── DuoBubble.qml           # DEFERRED: detached secondary Live Activity bubble
│   ├── GlassSurface.qml        # Frosted surface sampling a shared pre-blurred backdrop
│   ├── Icon.qml                # Material Symbols Rounded wrapper
│   ├── LiveSlotContent.qml     # Renderer for Live Activity slot kinds
│   ├── LiveWing.qml            # Left/right notch wing container
│   ├── MediaCard.qml           # Media player card
│   ├── MorphView.qml           # Animated view switcher
│   ├── NotchShape.qml          # Top-edge notch geometry with concave fillets
│   ├── ProgressRing.qml        # Vector circular progress ring
│   ├── RollingClock.qml        # Rolling digit clock
│   ├── Spring.qml              # iOS-style spring Behavior helper
│   ├── StatTile.qml            # System metric tile
│   ├── StripButton.qml         # Dashboard top-strip / dock button
│   ├── TrackCard.qml           # Compact track info card
│   ├── VolumeCard.qml          # Audio volume/sink card
│   └── Workspaces.qml          # Hyprland workspace capsules
├── panels/                     # 15 lazy-loaded panels (panels/<Key>Panel.qml)
│   ├── LauncherPanel.qml       # App launcher + integrated calculator (dock)
│   ├── NotificationsPanel.qml  # Notification center + DND (dock)
│   ├── MixerPanel.qml          # Audio mixer & sink/source switcher (dock)
│   ├── SysmonPanel.qml         # CPU/mem/net/process monitor (dock)
│   ├── RecorderPanel.qml       # Screen recorder controls & viewfinder (dock)
│   ├── TimerPanel.qml          # Interactive ruler timer (stopwatch mode is not reachable from the UI)
│   ├── WallpaperPanel.qml      # Wallpaper carousel & folder selector (dock)
│   ├── ClipboardPanel.qml      # cliphist text & image history (dock)
│   ├── NotesPanel.qml          # Markdown scratchpad (placeholder, dock)
│   ├── SettingsPanel.qml       # 3-tab settings & control center (dock)
│   ├── PowerPanel.qml          # Lock/Suspend/Logout/Reboot/Poweroff (dock)
│   ├── CalendarPanel.qml       # Month grid calendar (contextual)
│   ├── WeatherPanel.qml        # Hourly/7-day weather & city search (contextual)
│   ├── MediaPanel.qml          # Full MPRIS controls (contextual)
│   └── AuthPanel.qml           # DEFERRED: polkit/askpass prompt
├── scripts/
│   ├── run.sh                  # Low-memory launcher
│   ├── cliphist-thumbs.sh      # Clipboard image thumbnails + pruning
│   ├── launcher-apps.sh        # AppImage installer, user .desktop listing, and safe removal
│   ├── locked-start.sh         # Lockscreen crash supervisor for hyprland --locked-cmd
│   ├── magick-policy/policy.xml# Strict ImageMagick decode policy
│   ├── sudo-askpass.sh         # DEFERRED: FIFO bridge for Auth.qml
│   └── systemd/
│       └── hyprland-tty1.service # Locked Hyprland session on tty1
└── docs/
    ├── PANELS.md               # Architecture, panel contract, service contracts
    └── KNOWN-ISSUES.md         # Deferred features and non-functional areas
```

---

## 3. Core Architecture & Invariants

### State machine (`Island.qml`)

`win.mode` is derived, never assigned directly:

- `"panel"` when `panel !== ""`
- `"dashboard"` when `expanded === true`
- `"osd"` when `osd !== ""`
- `"compact"` otherwise

`win.notchHidden` hides the notch when `isGameActive && mode === "compact"` (fullscreen or game window detected via Hyprland `hasFullscreen` / window class / `"game"` tag, controlled by `IslandPrefs.hideInGames`).

### Wayland / Hyprland window rules

1. **Never bind `PanelWindow.implicitHeight` to the animated notch height.** It stays static (`modelData ? modelData.height : Theme.px(1080)`, capped at `Theme.px(660)`). Click-through is controlled by `mask: Region`.
2. **Focus grab debounce:** `HyprlandFocusGrab` is armed via `grabArmTimer` (180 ms) when switching to `WlrKeyboardFocus.Exclusive`, to avoid false `onCleared` collapses during focus handover. When a tray menu opens (`win.trayMenuOpen`), focus drops to `WlrKeyboardFocus.OnDemand`.
3. **Keyboard focus is only available in `dashboard` and `panel` modes.** OSDs use `WlrKeyboardFocus.None`; a text-input feature must be a panel, not an OSD.
4. A full-screen backdrop exists only while dashboard/panel is open (lazy `Loader`), with its own `PanelWindow` at `WlrLayer.Top`.

### Panel contract (`panels/<Key>Panel.qml`)

```qml
Item {
    property var host: null             // Island: closePanel(), backToDashboard(), collapse(), openPanel("key")
    property bool wantsKeyboard: false  // true -> forceActiveFocus() after loading
    property bool wantsTextInput: false // true -> Island should not steal printable keys
    implicitHeight: ...                 // REQUIRED. Width is set by the host. Keep height <= Theme.px(460).
}
```

- Panels load lazily via `Loader` (`win.loadedPanel`). Do heavy work on load or on demand; keep persistent state in services.
- `Esc` collapses the notch (handled by `Island.qml`). `Backspace` / right-click returns to the dashboard. If a panel needs `Esc` itself, set `event.accepted = true`.
- Never animate the panel window itself; animate content inside `MorphView`.
- After launching an app or copying content, call `host.collapse()`.

### Styling, motion, and zero-idle CPU

- **Scaling:** always `Theme.px(N)` (no raw pixel literals).
- **Fonts/icons:** `Theme.fontFamily`, `Theme.monoFamily`, `Theme.iconFamily`, `Icon { name: "<material_symbol>" }`.
- **Motion:** `Spring { }` for geometry; `NumberAnimation` with cubic easing for opacity/color. Enter slower than exit (`Theme.fadeIn` / `Theme.fadeOut`). Do not animate `Shape` tessellation; `NotchShape` already animates `Rectangle` primitives plus static ears.
- **Zero-idle CPU:** heavy or continuous work (cava spectrum, MPRIS position polling) is reference-counted via `activeConsumers` and must be 0% when nothing visible needs it. Preserve this pattern.
- **Reduced motion:** not implemented yet; if you add motion, keep durations/amplitudes centralized so it can be added in `Theme`.

---

## 4. Persistence Paths (XDG-aware)

All paths fall back to the legacy locations when the XDG variable is unset.

| Purpose | Path |
|---|---|
| Preferences | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/preferences.json` |
| Hyprland overrides | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/hyprland-settings.json` |
| App pins | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/pins.json` |
| Hidden apps | `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/hidden-apps.json` |
| Managed AppImages | `${XDG_DATA_HOME:-~/.local/share}/appimages/` + `${XDG_DATA_HOME:-~/.local/share}/applications/` |
| Launcher usage | `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/launcher-usage.json` |
| Notes (placeholder) | `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/notes/` |
| Calculator history | `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/` |
| Weather cache | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/weather/` |
| Clipboard thumbnails | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/cliphist-thumbs/` |
| Wallpaper selection | `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/wallpaper` + `wallpaper-dir` |
| Legacy wallpaper files | `~/.cache/dynamic-notch-wallpaper`, `~/.cache/dynamic-notch-walldir` (read-only migration fallback) |
| Recordings | `${XDG_VIDEOS_DIR:-$(xdg-user-dir VIDEOS || ~/Videos)}/Recordings` |

Prefer `Quickshell.env("XDG_*")` with the documented fallback. Do not add `$HOME/Pictures`, `$HOME/Wallpapers`, or distro-specific directories; use `xdg-user-dir` and user-selected folders.

---

## 5. IPC Reference (`IslandIpc.qml`)

Target name: `island` (`qs -p . ipc call island <command> [args...]`, or `qs ipc --pid <PID> call island ...`).

- **Navigation:** `toggle`, `close`, `open <panel>`, `media`, `mixer`, `nextPanel`, `prevPanel`
- **Audio & media:** `volUp`, `volDown`, `mute`, `cycleSink`, `toggleMic`, `playPause`, `nextTrack`, `prevTrack`
- **System & capture:** `dnd`, `record`, `refreshWeather`, `toggleKeepAwake`, `toggleNightLight`, `cycleCpuProfile`, `setCpuProfile <profile>`, `screenshotRegion`, `screenshotFull`, `screenshotTaken <mode>`
- **Settings app:** `settingsApp`, `openSettingsCategory <category>`
- **External Live Activity:** `liveStart <id> <label> <icon> <progress>`, `liveProgress <id> <progress> <label>`, `liveDone <id> <ok>`, `liveClear <id>`
- **Calls (Discord/Vencord ILA/LA):** `callIncoming <id> <caller> <app> <avatar> <subtitle>`, `callActive <id> <caller> <app> <avatar> <subtitle>`, `callUpdate <id> <muted> <deafened>`, `callEnd <id>`, `callExpand`, `callMinimize`
- **Session lock:** `lock`, `isLocked` (returns whether the session lock is currently engaged)
- **Deferred:** `askpass <msg> <actionId> <replyFile>` is non-functional; see `docs/KNOWN-ISSUES.md`.

---

## 6. Current Repository State

- **Latest commit:** `a75e7db` (`feat: new lockscreen`), on top of `4989a30` (`feat: lockscreen redesign`).
- **Working tree:** expect the P0 correctness pass and doc sync to be uncommitted. Inspect `git status` before starting; do not discard unrelated changes.
- **Session lock:** `LockScreen.qml` + `LockSurfaceContent.qml` + `services/Lock.qml`. `WlSessionLock` creates no surfaces while unlocked. PAM config is `login` from `/etc/pam.d`; a runtime sentinel at `$XDG_RUNTIME_DIR/dynamic-notch-lock-active` lets `scripts/locked-start.sh` tell an unlock exit from a crash.
- **Deferred:** polkit/sudo askpass (`Auth.qml`, `AuthPanel.qml`; automatic polkit registration is disabled), Duo Live Activity (`DuoBubble.qml`). See `docs/KNOWN-ISSUES.md`.
- **Notes** are an intentional placeholder, not a service.
- **Stopwatch:** `Timers` supports `"timer"` / `"stopwatch"` with laps, but no panel switches mode — the stopwatch is only reachable through `Timers.setMode("stopwatch")` from outside the UI. `TimerPanel` is timer-only and must not mutate `Timers.mode` on open.
- **Docs must stay in sync:** when adding a service/panel/component, update this file, `docs/PANELS.md`, and the README feature list.

---

## 7. Running, Testing & Verification

```bash
# Run with the low-memory wrapper
./scripts/run.sh

# Or run with a timeout during automated verification so no orphan process remains
timeout 15s qs -p . &
PID=$!
sleep 2
qs ipc --pid "$PID" call island open settings
grim -g "X,Y WxH" /tmp/test.png
```

- Use `qs ipc --pid "$PID"` so tests target the test instance, not the user's running shell.
- Panels load lazily: open one (`call island open <panel>`) before concluding a panel file is clean; a panel with a runtime error never loads until its `Loader` becomes active.
- For QML changes, verify on a real Hyprland session; `qmllint` is useful for syntax but does not know Quickshell types.
- Idle CPU must stay near 0%. Check with `pidstat -p "$(pgrep -n qs)" 1 30`.
- Test both single-monitor and multi-monitor, scale `0.75` / `1.15` / `2.0`, and fullscreen/game mode.
- After editing docs, check that the counts and paths in this file still match the tree. `docs/FEATURES-PROPOSAL.md` is gitignored and may be absent.

If modifying `native/` instead of the Quickshell files:

```bash
cmake -B native/build -S native && cmake --build native/build
```
