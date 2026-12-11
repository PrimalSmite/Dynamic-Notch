# Dynamic Notch Architecture & Contracts

## Terminology

Use these terms consistently in code, docs, and UI:

| Term | Meaning |
|---|---|
| **Notch** | The collapsed top-edge pill (`mode === "compact"`). |
| **Dashboard** | The expanded two-row surface (`expanded === true`). |
| **Panel** | A lazy-loaded screen inside the notch (`panel !== ""`). |
| **OSD** | A temporary popup (volume, layout, notification, track, etc.). |
| **Live Activity (LA)** | A persistent wing/widget in or beside the notch. |
| **Instant Live Activity (ILA)** | A transient OSD-style confirmation (clipboard, DND, mic, sink, gamepad, USB drive, …). |
| **Duo** | Detached secondary LA bubble — **deferred**. |
| **DND** | Do Not Disturb. |

---

## Structure

- `shell.qml` → `ShellRoot` that spawns:
  - a wallpaper background `PanelWindow` per screen (`WlrLayer.Background`, `Wallpapers`);
  - `Island.qml` per screen (`WlrLayer.Overlay`) — notch, Live Wings, OSDs, dashboard, one open panel;
  - a lazy `SettingsWindow` (`FloatingWindow`) controlled by `HyprConf.windowOpen`;
  - `LockScreen.qml` — a `WlSessionLock` (ext-session-lock-v1) bound to `Lock.locked`. It creates **zero surfaces** while unlocked; each locked screen gets a `WlSessionLockSurface` containing `LockSurfaceContent.qml`.
- `services/*.qml` — singletons (`pragma Singleton`, root `Singleton {}`), imported with `import qs.services`.
- `components/*.qml` — shared UI, imported with `import qs.components`.
- `panels/<Key>Panel.qml` — lazy panels. Key → file: `launcher` → `panels/LauncherPanel.qml`.
  - Dock (`panelOrder`): `launcher`, `notifications`, `mixer`, `sysmon`, `recorder`, `timer`, `wallpaper`, `clipboard`, `notes`, `settings`, `power`.
  - Contextual: `calendar`, `weather`, `media`.
  - Deferred: `auth` (polkit prompt is non-functional; see `docs/KNOWN-ISSUES.md`).
- `scripts/`:
  - `run.sh` — low-memory launcher (`MALLOC_ARENA_MAX=2`, `GLIBC_TUNABLES=glibc.malloc.hugetlb=0`).
  - `cliphist-thumbs.sh` + `magick-policy/policy.xml` — sandboxed ImageMagick thumbnails.
  - `locked-start.sh` — crash supervisor for `hyprland --locked-cmd`: restarts the shell locked on unexpected exit and falls back to `hyprlock` after repeated fast crashes, using the `$XDG_RUNTIME_DIR/dynamic-notch-lock-active` sentinel.
  - `systemd/hyprland-tty1.service` — unit that starts the locked Hyprland session on tty1.
  - `sudo-askpass.sh` — deferred FIFO bridge for `Auth.qml`.
- `native/` — experimental C++20/GLES3 prototype; not the active shell.

## Panel Contract

```qml
import QtQuick
import qs.services
import qs.components

Item {
    id: root
    property var host: null             // host.closePanel(), host.backToDashboard(), host.collapse(), host.openPanel("key")
    property bool wantsKeyboard: false  // true -> panel receives forceActiveFocus() after loading
    property bool wantsTextInput: false // true -> Island must not steal printable keys
    implicitHeight: ...                 // REQUIRED. Width is set by the host. Keep height <= Theme.px(460).
}
```

- Panels load via `Loader` only while open (`win.loadedPanel`). Do heavy work on load/demand; keep persistent state in services.
- `Esc` closes the panel / collapses the notch (handled by `Island.qml`). `Backspace` or right-click returns to the dashboard. If a panel needs `Esc` for an inner modal, set `event.accepted = true`.
- `PanelWindow.implicitHeight` must stay static (screen height, capped). Never bind it to the animated notch height; click-through is controlled by `mask: Region`.
- The window grabs keyboard input (`WlrKeyboardFocus.Exclusive`, or `OnDemand` while a tray menu is open) only in `dashboard`/`panel` mode, with a 180 ms `HyprlandFocusGrab` debounce.
- Clicking outside the notch collapses it. After launching an app or copying content, call `host.collapse()`.
- OSDs cannot receive text input. A capture/input feature must be a panel.

## Style & Shared Components

- All dimensions use `Theme.px(N)` (scaled by `Theme.s`, bound to `IslandPrefs.uiScale`). No bare pixel literals.
- Fonts: `Theme.fontFamily` (UI, configurable), `Theme.monoFamily`, `Theme.iconFamily` (`Material Symbols Rounded`), `Theme.glyphFamily`.
- Icons: `Icon { name: "<material_symbol>" }`.
- Colors: `Theme.text`, `Theme.text2`, `Theme.text3`, `Theme.card`, `Theme.cardHover`, `Theme.track`, `Theme.divider`; semantic `Theme.warn`, `Theme.alert`, `Theme.ok`; palette accents (`blue`, `green`, `orange`, `yellow`, `red`, `pink`, `purple`, `teal`, `mint`, `accent`).
- Motion: `Behavior on x { Spring {} }` for geometry; `NumberAnimation` with cubic easing for opacity/color. Press feedback scale `0.85–0.9`; hover `Theme.cardHover`.
- Shared components:
  - Primitives: `Icon`, `Bar`, `Spring`, `MorphView`, `Caret`, `NotchShape`, `ProgressRing`, `AudioWave`, `RollingClock`.
  - Dashboard/cards: `StatTile`, `MediaCard`, `TrackCard`, `VolumeCard`, `Workspaces`, `StripButton`.
  - Live Activity: `LiveWing`, `LiveSlotContent`, `DuoBubble` (deferred).

## Service Contracts Island Relies On

Do not rename or break these properties/signals — `Island.qml`, panels, and Live Wings bind to them directly.

- `IslandIpc`: `IpcHandler { target: "island" }` emitting `toggleRequested()`, `closeRequested()`, `openRequested(panel)`, `cycleRequested(delta)` and dispatching audio/media/recorder/live-task/screenshot/settings actions. `askpass` is deferred.
- `IslandPrefs`: persistent `preferences.json` (`uiScale`, `fontSize`, `fontFamily`, `accentColor`, `compactWidget`, `liveWingsEnabled`, `liveActivityStyle`, `hideInGames`, `recCountdown`, OSD toggles, etc.).
- `LiveActivity`: `activeItems`, `primaryKind`, `secondaryItems`, `isSplitMode`; IPC task slot (`ipcTask`, `startTask`, `updateTask`, `finishTask`, `clearTask`); `openMenu(kind, host)`, `quickAction(kind, button)`, `wheelAction(kind, dir, shift)`.
- `Notifs`: `list`, `unread`, `dnd`, signal `popup(n)`, `markRead()`, `dismiss(n)`, `invoke(n, actionId)`, `clear()`. Item: `{ id, appName, appIcon, image, summary, body, time, urgency, actions }`.
- `Weather`: `ready`, `temp`, `icon`, `iconColor`, `desc`, `city`, `hourly`, `daily`, `refresh()`, `setLocation()`, `searchCities()`.
- `Apps`: `pins`, `allEntries`, `launch(entry)`, `togglePin(id)`, `score(entry)`.
- `Timers`: `running`, `paused`, `mode` (`"timer"` / `"stopwatch"`), `totalSec`, `remainSec`, `elapsedSec`, `progress`, `display`, `compactDisplay`, `setMode(mode)`, `setPreset(s)`, `addSeconds(d)`, `toggleStart()`, `reset()`, `addLap()`, signal `finished()`. **The stopwatch has no UI entry point** — `TimerPanel` is timer-only and must not change `mode` on open.
- `Recorder`: `recording`, `counting`, `selectingRegion`, `elapsed`, `elapsedText`, `stop()`, `start(monitorName, forceTarget)`; signals `countdownStarted`, `countdownTick`, `countdownCancelled`, `recordingStarted`, `recordingSaved(filePath, durationText)`.
- `Audio`: `ready`, `volume`, `muted`, `icon`, `sinkName`, `sinkIcon`, `micMuted`, `micInUse`; `setVolume`, `step`, `toggleMute`, `toggleMic`, `cycleSink`; signals `volumeStepped`, `micMuteToggled`, `sinkSwitched`.
- `Media`: `player`, `playing`, `trackTitle`, `trackArtist`, `trackArtUrl`, `trackAccent`, `activeConsumers`; `togglePlay`, `next`, `prev`; signals `skipRequested`, `trackChanged`.
- `Keyboard`: `layout`, `shortCode`, `capsLock`, `submap`, `next()`, `resetSubmap()`, signal `switched()`.
- `Clipboard`: `entries`, `count`, `lastKind`, `lastPreview`, `lastColorHex`, `copy`, `remove`, `wipe`, `suppressCopied(ms)`, signal `copied()`.
- `SysInfo`: `cpu`, `mem`, `memUsedGb`, `memTotalGb`, `disk`, `cpuTemp`, `uptime`, `netDown`, `netUp`, `cpuHistory`, `topProcs`, `highLoadAlert`, `activeClients`.
- `SysToggles`: `nightLight`, `keepAwake`, `gameMode`; `toggleNightLight`, `toggleKeepAwake`, `toggleGameMode`, `takeScreenshotRegion`, `takeScreenshotFull`; signals `modeToggled`, `screenshotTaken`.
- `Devices`: `devices`, `count`, `connected`, `devicesOf(kind)`, `countOf(kind)`, `isConnected(kind)`, `typeInfo(kind)`, signal `deviceChanged(kind, name, connected, icon, id)` (configured declaratively in `DeviceTypes.qml`).
- `Clock`: shared tick for all clock consumers.
- `HyprConf`: `windowOpen`, `activeCategory`, `openWindow(category)`, `toggleWindow(category)`, `closeWindow()`; Hyprland options/monitors/keybinds sync.
- `Lock`: `locked`, `unlocking`, `startupLock`, `password`, `authenticating`, `errorMessage`, `mediaExpanded`, `lyricsOpen`, `lyricsText`, `lyricsLoading`, `avatarUrl`, `networkIcon`, `wallpaperUrl`; `lock(isStartup)`, `submit()`, `beginUnlock()`, `finishUnlock()`, `unlock()`, `toggleMediaExpanded()`, `toggleLyrics()`, `fetchLyrics()`; signals `authFailed`, `focusRequested`. Uses `PamContext` with the `login` config and writes the lock sentinel under `$XDG_RUNTIME_DIR`. Drives the `WlSessionLock` in `LockScreen.qml` — destroying it while locked leaves the compositor locked.
- `Auth`: **deferred/non-functional**. Do not depend on it.
- `Wallpapers`, `Calculator`, `FileSearch`, `Spectrum`, `Theme`, `Brightness`, `Paths`.

## Persistence

All XDG-aware with legacy fallbacks:

- Config: `${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/` (`preferences.json`, `pins.json`, `hyprland-settings.json`).
- State: `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/` (`launcher-usage.json`, `notes/`).
- Cache: `${XDG_CACHE_HOME:-~/.cache}/dynamic-notch/` (`weather/`, `cliphist-thumbs/`, `wallpaper`, `wallpaper-dir`).
- Recordings: `${XDG_VIDEOS_DIR:-$(xdg-user-dir VIDEOS || ~/Videos)}/Recordings`.

## IPC & Verification

```sh
./scripts/run.sh                                                        # low-memory launcher
qs -p .                                                                 # run directly (Wayland required)
qs ipc --pid <PID> call island toggle                                   # compact <-> dashboard
qs ipc --pid <PID> call island open <key>                               # open panel on a specific instance
qs ipc --pid <PID> call island liveStart id label icon 0.5              # start external LA task
qs ipc --pid <PID> call island liveProgress id 0.8 label                # update task
qs ipc --pid <PID> call island liveDone id true                         # finish task (auto-clears)
qs ipc --pid <PID> call island settingsApp                              # open standalone settings window
qs ipc --pid <PID> call island lock                                     # lock the session (WlSessionLock)
qs ipc --pid <PID> call island isLocked                                 # query lock state
grim -g "X,Y WxH" out.png                                               # capture screenshot
```

When testing, wrap `qs -p .` with `timeout` so no background instance is left behind, and target it with `--pid`.

Panels load lazily: a file can pass `qmllint` and still fail at runtime the first time its `Loader` becomes active. Open every affected panel via IPC, and check the instance log (`qs log --pid <PID>`) for `WARN scene` / `TypeError` before calling it verified.
