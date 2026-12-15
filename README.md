# Dynamic Notch (Quickshell)

> [!WARNING]
> **Personal Desktop Setup & Heavy WIP**
>
> This repository is heavily **vibecoded** and tailored to one personal desktop workflow (Hyprland on a stationary PC). The project is an active work in progress.
>
> **Typical laptop features are intentionally absent**: there is no battery indicator, no Wi-Fi network manager, and no Bluetooth controls (wired LAN is assumed).
>
> Most changes are tested on the author's machine, but QML expertise is limited, so AI assistance is used frequently. Contributions, cleanups, and suggestions are welcome.

Dynamic Notch is a Dynamic Island and control center for Wayland (**Hyprland**), built with QML on [Quickshell](https://outfoxxed.me/quickshell/).

---

## Demo

<img src="assets/demo.gif" width="100%" alt="Dynamic Notch Demo" />

> [Watch / Download Full Video with Audio (MP4)](assets/demo.mp4)

---

## Screenshots & Overview

### Notch, Dashboard & OSD Popups

| Compact Notch | Expanded Dashboard |
| :---: | :---: |
| <img src="assets/screenshots/01-notch-compact.png" width="400" alt="Compact Notch" /><br><sub>**Compact Notch**: Workspace capsules, clock, weather/CPU/LAN stats, layout indicator</sub> | <img src="assets/screenshots/02-notch-dashboard.png" width="500" alt="Expanded Dashboard" /><br><sub>**Expanded Dashboard**: Quick system controls, tray area, and dock capsules</sub> |

| Keyboard Layout OSD | Notification Toast OSD |
| :---: | :---: |
| <img src="assets/screenshots/03-osd-keyboard-layout.png" width="340" alt="Keyboard Layout OSD" /><br><sub>**Keyboard Layout OSD**: Instant badge upon layout switch</sub> | <img src="assets/screenshots/04-osd-notification-toast.png" width="440" alt="Notification Toast OSD" /><br><sub>**Notification Toast OSD**: Popup banner in notch on incoming notifications</sub> |

| Thermal/Load Alert in Compact Notch |
| :---: |
| <img src="assets/screenshots/26-notch-thermal-alert.png" width="400" alt="Thermal/Load Alert in Compact Notch" /><br><sub>**Thermal/Load Alert**: Red warning wing in the compact notch on high CPU load, CPU temperature or memory usage, next to workspace capsules, clock, weather and layout indicator</sub> |

### Live Activity & Instant OSD

| Media Player (Split LA) | Timer (Split LA) |
| :---: | :---: |
| <img src="assets/screenshots/18-live-activity-media.png" width="400" alt="Media Player Live Activity" /><br><sub>**Media Player**: Album art & progress on the left, 4-band `cava` audio wave on the right</sub> | <img src="assets/screenshots/19-live-activity-timer.png" width="400" alt="Timer Live Activity" /><br><sub>**Timer**: Crisp vector progress ring on the left and live countdown (`0:58`) on the right</sub> |

| Screen Recorder (Split LA) | Dual LA: Recorder + Media |
| :---: | :---: |
| <img src="assets/screenshots/20-live-activity-recorder.png" width="400" alt="Screen Recorder Live Activity" /><br><sub>**Screen Recorder**: Pulsing indicator on the left and recording duration on the right</sub> | <img src="assets/screenshots/24-live-activity-duo-rec-media-v2.png" width="400" alt="Dual Live Activity Recorder and Media" /><br><sub>**Dual Widgets**: Screen recording (`0:07`) on the left + media album art on the right</sub> |

| Dual LA: Media + Timer | Clipboard Instant OSD |
| :---: | :---: |
| <img src="assets/screenshots/25-live-activity-duo-timer-media.png" width="400" alt="Dual Live Activity Media and Timer" /><br><sub>**Dual Widgets**: Media album art on the left + compact timer icon on the right</sub> | <img src="assets/screenshots/21-instant-osd-clipboard.png" width="400" alt="Clipboard Instant OSD" /><br><sub>**Clipboard OSD**: Full-notch instant confirmation upon copying</sub> |

| Do Not Disturb On OSD | Notifications On OSD |
| :---: | :---: |
| <img src="assets/screenshots/22-instant-osd-dnd-on.png" width="400" alt="Do Not Disturb OSD" /><br><sub>**DND Enabled**: Instant full-notch feedback when toggling Do Not Disturb</sub> | <img src="assets/screenshots/23-instant-osd-dnd-off.png" width="400" alt="Notifications On OSD" /><br><sub>**Notifications On**: Matching full-notch feedback when DND is disabled</sub> |

| Track Change ILA | Timer Finished ILA |
| :---: | :---: |
| <img src="assets/screenshots/27-instant-osd-media.png" width="400" alt="Track Change Instant Live Activity" /><br><sub>**Track Change ILA**: Album art, track title, artist and 4-band `cava` wave on track change</sub> | <img src="assets/screenshots/28-instant-osd-timer.png" width="400" alt="Timer Finished Instant Live Activity" /><br><sub>**Timer Finished ILA**: Interactive `Time's Up!` banner with `+1m` and `Repeat` quick actions</sub> |

| Gamepad Connected OSD | Gamepad Disconnected OSD |
| :---: | :---: |
| <img src="assets/screenshots/29-instant-osd-gamepad-connected.png" width="400" alt="Gamepad Connected OSD" /><br><sub>**Gamepad Connected**: Instant notch feedback when a controller connects</sub> | <img src="assets/screenshots/30-instant-osd-gamepad-disconnected.png" width="400" alt="Gamepad Disconnected OSD" /><br><sub>**Gamepad Disconnected**: Instant notch feedback when a controller disconnects</sub> |

| Recording Countdown ILA | |
| :---: | :---: |
| <img src="assets/screenshots/31-instant-osd-rec-countdown.png" width="400" alt="Recording Countdown ILA" /><br><sub>**Recording Countdown ILA**: Crisp white circular progress ring & countdown before screen recording starts</sub> | |

### Interactive Panels

| Launcher & App Search | Integrated Scientific Calculator |
| :---: | :---: |
| <img src="assets/screenshots/05-launcher-apps.png" width="420" alt="Application Launcher" /><br><sub>**App Launcher**: Instant search, launch frequency ranking and pinning</sub> | <img src="assets/screenshots/06-launcher-calculator.png" width="420" alt="Scientific Calculator" /><br><sub>**Engineering Calculator**: Trigonometry, logs, factorials, calculation history</sub> |

| Settings & Control Center | Accurate Resource Monitor |
| :---: | :---: |
| <img src="assets/screenshots/07-settings-control-center.png" width="420" alt="Settings & Control Center" /><br><sub>**Settings Panel (3 tabs)**: Scale, font family modal, hardware toggles, LAN IP</sub> | <img src="assets/screenshots/08-sysmon-processes.png" width="420" alt="Resource Monitor" /><br><sub>**Sysmon**: `/proc` deltas matching `btop`, load sparkline, aligned tabular columns</sub> |

| Audio Mixer & Device Output | Screen Recorder |
| :---: | :---: |
| <img src="assets/screenshots/09-audio-mixer.png" width="420" alt="Audio Mixer" /><br><sub>**Audio Mixer**: PipeWire output sink switcher, mic bar, per-app streams</sub> | <img src="assets/screenshots/10-screen-recorder.png" width="420" alt="Screen Recorder" /><br><sub>**Screen Recorder**: Viewfinder frame, live audio waveforms, FPS and source toggles</sub> |

| Interactive Ruler Timer | Wallpaper Switcher |
| :---: | :---: |
| <img src="assets/screenshots/11-interactive-timer.png" width="380" alt="Interactive Timer" /><br><sub>**Timer**: Scrubbable horizontal ruler, countdown controls, stopwatch with laps</sub> | <img src="assets/screenshots/14-wallpaper-switcher.png" width="440" alt="Wallpaper Switcher" /><br><sub>**Wallpaper Switcher**: Carousel gallery, folder selection, instant random wallpaper</sub> |

| Weather Forecast | Localized Calendar |
| :---: | :---: |
| <img src="assets/screenshots/12-weather-forecast.png" width="440" alt="Weather Forecast" /><br><sub>**Live Weather**: Hourly & 7-day forecast, global geocoding city search, IP locator</sub> | <img src="assets/screenshots/13-calendar.png" width="440" alt="Calendar" /><br><sub>**Calendar**: Localized weekday/month, weather badge, month grid navigation</sub> |

| Clipboard History | Notification Center |
| :---: | :---: |
| <img src="assets/screenshots/15-clipboard-manager.png" width="420" alt="Clipboard Manager" /><br><sub>**Clipboard History**: Text and image previews via `cliphist` with delete & wipe</sub> | <img src="assets/screenshots/16-notification-center.png" width="420" alt="Notification Center" /><br><sub>**Notification Center**: Notification history, DND switcher, batch clear</sub> |

| Power & Session Menu | |
| :---: | :---: |
| <img src="assets/screenshots/17-power-menu.png" width="420" alt="Power Menu" /><br><sub>**Power Menu**: Lock, Suspend, Log Out, Reboot, Power Off with confirmation</sub> | |

---

## Highlights

- **Dynamic Island / Notch**:
  - Automatically collapses to a sleek top-edge notch with smooth spring animations.
  - Compact widgets: Workspaces capsules with active glow, rolling clock, weather / CPU / LAN stats, and keyboard layout indicator.
  - Dynamic OSD popups on volume changes, keyboard layout switches, and incoming desktop notifications.
  - Native fullscreen and game detection to automatically hide or yield focus during gameplay.
- **Live Activity & Instant OSD**:
  - Unified priority queue for persistent wings: Screen Recorder, Timer/Stopwatch, Media Player (album art + 4-band `cava` audio-reactive wave), Microphone Privacy, Thermal/Load alerts, System Modes, Muted Output, and IPC background tasks.
  - Supports **Inside Notch** (side-by-side dual widgets with scroll-wheel cycling and transition animations). The **Duo Circles** mode is currently deferred and disabled.
  - Compact, uniform-width **Instant OSD** popups for Keyboard Layout (`EN English` / `RU Russian`), Clipboard Copy, Do Not Disturb, and Caps Lock with bidirectional rolling transitions and icon spring feedback.
- **Rich Interactive Panels**:
  - **Settings & Control Center (`settings`)**:
    - **Notch & UI**: Compact widget switcher, clock seconds toggle, auto-collapse, interface scale slider, base font size slider, and a searchable modal font family selector with live filtering.
    - **Controls & Audio**: PipeWire audio sink output switcher, microphone mute, brightness slider, night light (`hyprsunset`), Do Not Disturb toggle, game mode toggle, keep-awake inhibitor (`systemd-inhibit`), and quick recording.
    - **System & Tools**: Host and user info, uptime counter, LAN IP card with one-click clipboard copy, region / fullscreen screenshots (`slurp` + `grim`), and quick launchers (`pavucontrol`, `btop`, terminal).
  - **Launcher & Scientific Calculator (`launcher`)**:
    - Instant desktop application search with usage ranking and pinning.
    - Integrated engineering math engine supporting basic arithmetic, factorials (`5!`), trigonometric functions with degree support (`sin(30°)`), logarithms, roots, constants (`pi`, `e`, `tau`), and persistent calculation history with one-click copy.
  - **Wallpaper Switcher (`wallpaper`)**:
    - Compact wallpaper carousel gallery with instant preview, folder selector, random wallpaper hotkey (`R`), and persistent caching with crossfade transitions.
  - **Accurate Resource Monitor (`sysmon`)**:
    - Process and CPU measurement directly parsing `/proc/stat` & `/proc/[pid]/stat` deltas matching `btop` / `htop` (total CPU utilization percentage, memory usage, real-time CPU sparkline, network speed, and top 5 processes with aligned tabular columns).
  - **Interactive Timer & Stopwatch (`timer`)**:
    - Animated horizontal tick ruler with drag scrubbing and wheel adjustment.
    - Dual states (idle preset configuration vs running countdown with pause/reset), plus stopwatch mode with lap history.
  - **Screen Recorder (`recorder`)**:
    - Viewfinder frame with corner brackets, live audio waveform visualizers for mic and desktop, audio source toggles, FPS switcher, and recent recordings management.
  - **Weather Forecast (`weather`)**:
    - Live Open-Meteo weather with condition badges, hourly precipitation/temperature graphs, 7-day outlook, global city geocoding search (Cyrillic & Latin support), automatic IP geolocation, and persistent location caching.
  - **Calendar (`calendar`)**:
    - Compact minimalist month grid with localized weekday/month headers, today highlight, and keyboard/wheel navigation.
  - **Media Player (`media`)**:
    - MPRIS integration with smart YouTube thumbnail extraction, title cleanup, and lazy progress polling (0% idle CPU overhead).
  - **Audio Mixer (`mixer`)**:
    - Master volume, default input/output switcher, and per-application audio stream controls.
  - **Clipboard History (`clipboard`)**:
    - Clipboard history with image thumbnail previews powered by `cliphist` and `wl-copy`.
  - **Quick Notes (`notes`)** — placeholder:
    - Minimal Markdown scratchpad persisted under `${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/notes/`. No search or quick-capture yet.
  - **Power Menu (`power`)**:
    - Lock screen, suspend, logout, reboot, and power off with confirmation.
  - **Session Lock Screen**:
    - Native `ext-session-lock-v1` lock surface (`LockScreen.qml`), created only while locked — zero surfaces, GPU and CPU cost when unlocked.
    - PAM password prompt with inline error handling, user avatar, live clock, network status, and a compact notification log.
    - Media card with album art, playback controls, and a lyrics view fetched from [lrclib.net](https://lrclib.net).
    - `scripts/locked-start.sh` supervises the lock: if the shell crashes while locked it restarts locked, and falls back to `hyprlock` after repeated fast crashes. `scripts/systemd/hyprland-tty1.service` wires it into a boot-time locked session.
  - **Standalone Settings App**:
    - Hyprland/system settings window (`SettingsWindow.qml`): monitors, layout, decoration, input, keybinds, and Island/UI options, with live `hyprctl` apply.
  - **Gamepad OSD**:
    - Connect/disconnect feedback for wired, Bluetooth, and 2.4 GHz dongle controllers.
  - **USB Drive OSD**:
    - Connect/disconnect feedback for USB flash drives and external USB storage, with the drive label and a status badge.

---

## Dependencies

### Core
- `quickshell` (Wayland layer-shell engine)
- `hyprland`

### Utilities
- `pipewire`, `wireplumber` (audio control and sink management)
- `cliphist`, `wl-clipboard`, `imagemagick` (clipboard history and thumbnail generation)
- `grim`, `slurp` (screenshot capture and screen region selection)
- `gpu-screen-recorder` (screen and window recording)
- `cava` (optional, 4-band audio-reactive wave in Media Live Activity)
- `hyprsunset` (optional, night light color temperature)
- `curl` (weather API and IP geolocation)
- `libnotify` (`notify-send` for desktop toast notifications)
- `python3` (Hyprland settings sync, keybind editing, and the lock-screen lyrics lookup)
- `xdg-user-dirs` (resolve XDG Pictures/Videos directories)
- `awww`, `swww`, or `hyprpaper` (optional; apply wallpapers)
- `zenity` or `kdialog` (optional; wallpaper folder/file picker; the panel shows a hint when neither is installed)
- `brightnessctl` or `ddcutil` (optional; display brightness)
- PAM (`/etc/pam.d/login`) (session unlock; `Quickshell.Services.Pam`)
- `hyprlock` (optional; fallback used by `scripts/locked-start.sh` after repeated shell crashes while locked)
- A system polkit agent such as `hyprpolkitagent` (required for polkit prompts; the built-in prompt is deferred)

### Recommended Fonts
- **Interface**: *SF Pro Display* (`apple-fonts`, configurable via Settings panel)
- **Monospace**: *SF Mono* (`apple-fonts`)
- **Icons**: *Material Symbols Rounded* (bundled in `assets/fonts/MaterialSymbolsRounded.ttf`; installed automatically by the Arch package, or copy to `~/.local/share/fonts/` for manual setup)
- **Glyphs**: *Hack Nerd Font Propo* (`ttf-hack-nerd`)

---

## Installation & Running

### Option A: Arch Linux (AUR / Local Package) — *Experimental / Testing*

> [!NOTE]
> The AUR/package setup in `packaging/aur/` is currently **experimental** and may not work out-of-the-box on all setups yet.
> Also, the package is **not published on AUR yet** because new AUR account registration is currently closed — for now, use the local build below.

1. **Build & install locally** (or via an AUR helper once published):
   ```bash
   cd packaging/aur
   makepkg -si
   # or via yay (also resolves AUR dependencies like quickshell & apple-fonts):
   yay -Bi .
   ```

2. **Optional: link or copy config to `~/.config/quickshell/dynamic-notch`:**
   ```bash
   dynamic-notch init          # symlink to /etc/xdg/quickshell/dynamic-notch
   # or
   dynamic-notch init --copy   # editable local copy
   ```

3. **Run & Autostart in Hyprland:**
   ```bash
   # Manual test run
   dynamic-notch
   # or: qs -c dynamic-notch
   ```
   ```ini
   # ~/.config/hypr/hyprland.conf
   exec-once = dynamic-notch -d
   ```
   ```lua
   -- ~/.config/hypr/hyprland.lua (v0.57+)
   hl.exec("dynamic-notch -d")
   ```

### Option B: Manual Installation (Git Clone)

#### 1. Clone the repository
```bash
git clone https://github.com/PrimalSmite/Dynamic-Notch.git ~/.config/quickshell/dynamic-notch
```

#### 2. Manual Test Run
```bash
# Standard run
qs -p ~/.config/quickshell/dynamic-notch

# Or using the low-memory launcher (sets MALLOC_ARENA_MAX=2 and GLIBC_TUNABLES)
~/.config/quickshell/dynamic-notch/scripts/run.sh
```

#### 3. Autostart in Hyprland

##### Hyprland Lua (`hyprland.lua` / v0.57+)
```lua
hl.exec("~/.config/quickshell/dynamic-notch/scripts/run.sh -d")
-- or: hl.exec("qs -d -p ~/.config/quickshell/dynamic-notch")
```

##### Classic `hyprland.conf`
```ini
exec-once = ~/.config/quickshell/dynamic-notch/scripts/run.sh -d
# or: exec-once = qs -d -p ~/.config/quickshell/dynamic-notch
```

---

## IPC Keybindings & Hotkeys

> [!TIP]
> If you installed via the Arch package (`Option A`), use `qs -c dynamic-notch ipc call island ...` instead of `qs -p ~/.config/quickshell/dynamic-notch ipc call island ...`.

### Hyprland Lua (`hyprland.lua` / v0.57+)

Add these bindings to your Hyprland Lua configuration (e.g., `~/.config/hypr/hyprland/keybinds.lua`):

```lua
local notch_cmd = function(cmd)
    return hl.dsp.exec_cmd("qs -p ~/.config/quickshell/dynamic-notch ipc call island " .. cmd)
end

-- Toggle main notch dashboard
hl.bind("SUPER + Space", notch_cmd("toggle"))

-- Open specific panels directly in notch
hl.bind("SUPER + D", notch_cmd("open launcher"))
hl.bind("SUPER + V", notch_cmd("open clipboard"))
hl.bind("SUPER + N", notch_cmd("open notifications"))
hl.bind("SUPER + M", notch_cmd("open mixer"))
hl.bind("SUPER + W", notch_cmd("open weather"))
hl.bind("SUPER + S", notch_cmd("open settings"))
hl.bind("SUPER + Shift + S", notch_cmd("settingsApp"))
hl.bind("SUPER + Escape", notch_cmd("close"))

-- Media & Volume keys (with locked/repeating flags)
hl.bind("XF86AudioRaiseVolume", notch_cmd("volUp"), { locked = true, repeating = true })
hl.bind("XF86AudioLowerVolume", notch_cmd("volDown"), { locked = true, repeating = true })
hl.bind("XF86AudioMute",        notch_cmd("mute"), { locked = true })
hl.bind("XF86AudioPlay",        notch_cmd("playPause"), { locked = true })
hl.bind("XF86AudioNext",        notch_cmd("nextTrack"), { locked = true })
hl.bind("XF86AudioPrev",        notch_cmd("prevTrack"), { locked = true })
```

### Classic `hyprland.conf`

```ini
# Toggle the main notch dashboard
bind = SUPER, Space, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island toggle

# Open specific panels directly in the notch
bind = SUPER, D, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open launcher
bind = SUPER, V, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open clipboard
bind = SUPER, N, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open notifications
bind = SUPER, M, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open mixer
bind = SUPER, W, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open weather
bind = SUPER, S, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island open settings
bind = SUPER SHIFT, S, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island settingsApp
bind = SUPER, Escape, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island close

# Media & Volume shortcuts
bind = , XF86AudioRaiseVolume, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island volUp
bind = , XF86AudioLowerVolume, exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island volDown
bind = , XF86AudioMute,        exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island mute
bind = , XF86AudioPlay,        exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island playPause
bind = , XF86AudioNext,        exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island nextTrack
bind = , XF86AudioPrev,        exec, qs -p ~/.config/quickshell/dynamic-notch ipc call island prevTrack
```

---

## Optional: Discord Call Live Activity (Vencord / Vesktop)

Dynamic Notch includes a persistent **Call ILA** for incoming calls (Accept / Decline, right-click to minimize to regular LA) and an active **Call LA** wing (live call duration on the left, voice waveform on the right, click to Mute / Hangup).

To connect Discord via the bundled Vencord userplugin:

```bash
./integrations/vencord/install.sh
```

Then fully restart Discord and enable **DynamicNotchCalls** in **Settings → Vencord → Plugins**.
See [integrations/vencord/dynamicNotchCalls/README.md](integrations/vencord/dynamicNotchCalls/README.md) for Vesktop and manual build instructions.

---

## Known Issues & Deferred Work

- **Polkit / sudo askpass** (`auth`) is non-functional and shelved. Its polkit-agent registration is disabled so the shell cannot intercept system prompts; use the desktop's normal polkit agent.
- **Duo Live Activity** is disabled; inline wings are the supported layout.
- **Notes** are a placeholder, not a service.
- **Stopwatch** mode exists in `Timers` and renders in Live Activity, but no panel switches to it yet.
- Optional tools (`cava`, `cliphist`, `gpu-screen-recorder`, `hyprsunset`, `grim`/`slurp`, `zenity`/`kdialog`, wallpaper daemons) must degrade gracefully when missing.
- **Reloading while locked is unsafe.** A config reload destroys the `WlSessionLock` while the compositor stays locked, which can strand the session. Lock/unlock cycles are fine; avoid `qs` reload in a locked state until this is hardened.

See [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md) for details.

---

## Documentation

- Architecture, panel contracts, terminology, and service APIs: [docs/PANELS.md](docs/PANELS.md)
- Deferred features and known limitations: [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md)
- Agent handoff & developer onboarding guide: [AGENTS.md](AGENTS.md)
- Current project handoff and backlog: [HANDOFF.md](HANDOFF.md)
