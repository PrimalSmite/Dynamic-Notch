pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// Global system mode toggles (Night Light, Keep-Awake, Game Mode) shared across
// SettingsPanel and compact Notch Live Activity wings.
Singleton {
    id: root

    property bool nightLight: false
    property int nightTemp: 4200
    property bool keepAwake: false
    property bool gameMode: false
    property bool hasHyprsunset: true
    property bool hasSystemdInhibit: true
    property bool hasLuaConfig: false

    // Saved Hyprland option values before enabling Game Mode so disabling restores them cleanly
    property var _savedGameOpts: null

    // Sync state on startup/reload with running background processes and binary availability
    Process {
        id: syncProc
        running: true
        command: [
            "sh", "-c",
            "command -v hyprsunset >/dev/null 2>&1 && echo HS=1 || echo HS=0; " +
            "command -v systemd-inhibit >/dev/null 2>&1 && echo SI=1 || echo SI=0; " +
            "pgrep -x hyprsunset >/dev/null 2>&1 && echo NL=1 || echo NL=0; " +
            "[ -f \"${XDG_CONFIG_HOME:-$HOME/.config}/hypr/hyprland.lua\" ] && echo LUA=1 || echo LUA=0"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = text.trim().split("\n");
                for (let i = 0; i < lines.length; i++) {
                    if (lines[i] === "HS=0") root.hasHyprsunset = false;
                    else if (lines[i] === "SI=0") root.hasSystemdInhibit = false;
                    else if (lines[i] === "NL=1") root.nightLight = true;
                    else if (lines[i] === "LUA=1") root.hasLuaConfig = true;
                }
            }
        }
    }

    property bool _restartingNight: false

    // Debounced hyprsunset launcher to avoid Wayland gamma-control race when restarting or dragging slider
    Timer {
        id: nightApplyTimer
        interval: 120
        onTriggered: {
            if (!root.nightLight || !root.hasHyprsunset) return;
            root._restartingNight = true;
            nightRestartProc.running = false;
            nightRestartProc.command = [
                "sh", "-c",
                "pkill -x hyprsunset 2>/dev/null; i=0; while pgrep -x hyprsunset >/dev/null 2>&1 && [ $i -lt 15 ]; do sleep 0.03; i=$((i+1)); done; exec hyprsunset -t \"$1\" >/dev/null 2>&1",
                "_", String(root.nightTemp)
            ];
            nightRestartProc.running = true;
            root._restartingNight = false;
        }
    }

    Process {
        id: nightRestartProc
        onExited: (code) => {
            if (root._restartingNight) return;
            if (code !== 0 && root.nightLight) {
                // Only clear if hyprsunset actually failed to stay running
                nightCheckProc.running = false;
                nightCheckProc.running = true;
            }
        }
    }

    Process {
        id: nightCheckProc
        command: ["pgrep", "-x", "hyprsunset"]
        onExited: (code) => {
            if (code !== 0) root.nightLight = false;
        }
    }

    // Managed systemd-inhibit process (no /tmp PID files, clean termination on disable or shell exit)
    Process {
        id: keepAwakeProc
        command: ["systemd-inhibit", "--what=idle", "--who=DynamicNotch", "--why=KeepAwake", "sleep", "infinity"]
        onExited: {
            root.keepAwake = false;
        }
    }

    Process {
        id: gameSaveProc
        command: [
            "python3", "-c",
            "import subprocess, json\n" +
            "opts = ['animations:enabled', 'decoration:blur:enabled', 'general:gaps_in', 'general:gaps_out']\n" +
            "saved = {}\n" +
            "for o in opts:\n" +
            "    try:\n" +
            "        out = subprocess.check_output(['hyprctl', 'getoption', o, '-j'], text=True)\n" +
            "        obj = json.loads(out)\n" +
            "        if 'bool' in obj: saved[o] = bool(obj['bool'])\n" +
            "        elif 'int' in obj: saved[o] = int(obj['int'])\n" +
            "        elif 'css' in obj: saved[o] = int(str(obj['css']).split()[0])\n" +
            "    except Exception: pass\n" +
            "print(json.dumps(saved))"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    root._savedGameOpts = JSON.parse(text.trim() || "{}");
                } catch (e) {
                    root._savedGameOpts = ({});
                }
                if (root.gameMode) {
                    if (root.hasLuaConfig) {
                        Quickshell.execDetached([
                            "hyprctl", "-r", "eval",
                            "hl.config({ ['animations.enabled'] = false, ['decoration.blur.enabled'] = false, ['general.gaps_in'] = 0, ['general.gaps_out'] = 0 })"
                        ]);
                    } else {
                        Quickshell.execDetached([
                            "hyprctl", "--batch",
                            "keyword animations:enabled 0 ; keyword decoration:blur:enabled 0 ; keyword general:gaps_in 0 ; keyword general:gaps_out 0"
                        ]);
                    }
                }
            }
        }
    }

    signal modeToggled(string modeKey, bool enabled)
    signal screenshotTaken(string mode)

    function setNightTemp(temp) {
        nightTemp = Math.max(2500, Math.min(6500, Math.round(temp)));
        if (nightLight && hasHyprsunset) {
            nightApplyTimer.restart();
        }
    }

    function toggleNightLight() {
        if (!nightLight && !hasHyprsunset) return;
        nightLight = !nightLight;
        modeToggled("nightLight", nightLight);
        if (nightLight) {
            nightApplyTimer.restart();
        } else {
            nightApplyTimer.stop();
            nightRestartProc.running = false;
            Quickshell.execDetached(["pkill", "-x", "hyprsunset"]);
        }
    }

    function toggleKeepAwake() {
        if (!keepAwake && !hasSystemdInhibit) return;
        keepAwake = !keepAwake;
        modeToggled("keepAwake", keepAwake);
        if (keepAwake) {
            keepAwakeProc.running = false;
            keepAwakeProc.running = true;
        } else {
            keepAwakeProc.running = false;
        }
    }

    function toggleGameMode() {
        gameMode = !gameMode;
        modeToggled("gameMode", gameMode);
        if (gameMode) {
            gameSaveProc.running = false;
            gameSaveProc.running = true;
        } else if (_savedGameOpts && Object.keys(_savedGameOpts).length > 0) {
            if (hasLuaConfig) {
                const pairs = [];
                for (const k in _savedGameOpts) {
                    const dk = k.replace(/:/g, ".");
                    const v = _savedGameOpts[k];
                    const lv = (typeof v === "boolean") ? (v ? "true" : "false") : String(v);
                    pairs.push("[\"" + dk + "\"] = " + lv);
                }
                Quickshell.execDetached(["hyprctl", "-r", "eval", "hl.config({ " + pairs.join(", ") + " })"]);
            } else {
                const cmds = [];
                for (const k in _savedGameOpts) {
                    const v = _savedGameOpts[k];
                    const kv = (typeof v === "boolean") ? (v ? "1" : "0") : String(v);
                    cmds.push("keyword " + k + " " + kv);
                }
                Quickshell.execDetached(["hyprctl", "--batch", cmds.join(" ; ")]);
            }
            _savedGameOpts = null;
        } else {
            Quickshell.execDetached(["hyprctl", "reload"]);
        }
    }

    Process {
        id: screenshotProc
        property string modeName: "region"
        onExited: (code) => {
            if (code === 0) {
                Clipboard.suppressCopied(1500);
                root.screenshotTaken(modeName);
            }
        }
    }

    function takeScreenshotRegion() {
        if (screenshotProc.running) return;
        Clipboard.suppressCopied(2500);
        screenshotProc.modeName = "region";
        screenshotProc.command = [
            "sh", "-c",
            "command -v grim >/dev/null 2>&1 && command -v slurp >/dev/null 2>&1 && command -v wl-copy >/dev/null 2>&1 || exit 127; " +
            "sleep 0.25 && REG=$(slurp </dev/null) && [ -n \"$REG\" ] || exit 1; " +
            "tmp=$(mktemp) || exit 1; trap 'rm -f -- \"$tmp\"' EXIT; " +
            "grim -g \"$REG\" -- \"$tmp\" && [ -s \"$tmp\" ] && wl-copy < \"$tmp\""
        ];
        screenshotProc.running = true;
    }

    function takeScreenshotFull() {
        if (screenshotProc.running) return;
        Clipboard.suppressCopied(2500);
        screenshotProc.modeName = "full";
        screenshotProc.command = [
            "sh", "-c",
            "command -v grim >/dev/null 2>&1 && command -v wl-copy >/dev/null 2>&1 || exit 127; " +
            "sleep 0.25; tmp=$(mktemp) || exit 1; trap 'rm -f -- \"$tmp\"' EXIT; " +
            "grim -- \"$tmp\" && [ -s \"$tmp\" ] && wl-copy < \"$tmp\""
        ];
        screenshotProc.running = true;
    }
}
