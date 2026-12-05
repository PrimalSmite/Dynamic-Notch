pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Shared display brightness controller for SettingsPanel and SettingsWindow.
// Caches DDC/CI I2C buses once and serializes setvcp calls to prevent I2C bus storms.
Singleton {
    id: root

    property real level: 0.8
    property bool initialized: false
    property var _ddcBuses: []
    property bool _hasBacklight: false
    property int _pendingPct: -1

    function ensureInit() {
        if (initialized || initProc.running) return;
        initProc.running = true;
    }

    function setLevel(v) {
        const clamped = Math.max(0.05, Math.min(1.0, Number(v)));
        if (!isFinite(clamped)) return;
        level = clamped;
        _pendingPct = Math.round(clamped * 100);
        applyTimer.restart();
    }

    Timer {
        id: applyTimer
        interval: 120
        repeat: false
        onTriggered: root._flushApply()
    }

    function _flushApply() {
        if (_pendingPct < 0 || applyProc.running) return;
        const pct = _pendingPct;
        _pendingPct = -1;
        const buses = _ddcBuses.join(" ");
        applyProc.command = [
            "sh", "-c",
            "VAL=\"$1\"; HAS_BL=\"$2\"; BUSES=\"$3\"; " +
            "if [ \"$HAS_BL\" = \"1\" ] && command -v brightnessctl >/dev/null 2>&1; then " +
            "  brightnessctl -c backlight set \"${VAL}%\" >/dev/null 2>&1; " +
            "fi; " +
            "if [ -n \"$BUSES\" ] && command -v ddcutil >/dev/null 2>&1; then " +
            "  for b in $BUSES; do " +
            "    ddcutil --bus \"$b\" --noverify --sleep-multiplier .1 setvcp 10 \"$VAL\" >/dev/null 2>&1; " +
            "  done; " +
            "fi",
            "_", String(pct), _hasBacklight ? "1" : "0", buses
        ];
        applyProc.running = true;
    }

    Process {
        id: applyProc
        onExited: {
            if (root._pendingPct >= 0) root._flushApply();
        }
    }

    Process {
        id: initProc
        command: [
            "sh", "-c",
            "BL=0; PCT=''; " +
            "if [ -n \"$(ls -A /sys/class/backlight 2>/dev/null)\" ] && command -v brightnessctl >/dev/null 2>&1; then " +
            "  BL=1; " +
            "  PCT=$(brightnessctl -c backlight -m 2>/dev/null | awk -F, 'NR==1{gsub(/%/,\"\",$4); print $4}'); " +
            "fi; " +
            "BUSES=''; " +
            "if command -v ddcutil >/dev/null 2>&1; then " +
            "  BUSES=$(ddcutil detect --brief 2>/dev/null | sed -n 's/.*\\/dev\\/i2c-\\([0-9]*\\).*/\\1/p' | tr '\\n' ' '); " +
            "  if [ -z \"$PCT\" ] && [ -n \"$BUSES\" ]; then " +
            "    FIRST=$(printf '%s' \"$BUSES\" | awk '{print $1}'); " +
            "    PCT=$(ddcutil --bus \"$FIRST\" --noverify getvcp 10 --terse 2>/dev/null | awk '{if($4+0>0) printf \"%d\", ($4*100)/($5>0?$5:100)}'); " +
            "  fi; " +
            "fi; " +
            "printf '%s\\t%s\\t%s\\n' \"$BL\" \"$BUSES\" \"$PCT\""
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                root.initialized = true;
                const parts = text.trim().split("\t");
                root._hasBacklight = (parts[0] === "1");
                const rawBuses = (parts[1] || "").trim();
                root._ddcBuses = rawBuses ? rawBuses.split(/\s+/).filter(b => /^\d+$/.test(b)) : [];
                const pct = parseInt(parts[2] || "", 10);
                if (!isNaN(pct) && pct >= 5 && pct <= 100 && root._pendingPct < 0) {
                    root.level = pct / 100.0;
                }
            }
        }
    }
}
