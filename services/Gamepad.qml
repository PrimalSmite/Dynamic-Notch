pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Tracks gamepad / controller connection & disconnection via udev (0% idle CPU).
// Works with 2.4GHz dongles (e.g. 8BitDo Ultimate 2C), wired USB, and Bluetooth controllers.
Singleton {
    id: root

    property var devices: []
    readonly property int count: devices.length
    readonly property bool connected: count > 0

    property string lastName: ""
    property string lastShortName: ""
    property bool lastConnected: false
    property bool available: true

    property var _devMap: ({})
    property var _curEvent: null
    property var _pendingResolve: []
    property int _respawnFailures: 0

    signal connectionChanged(string name, bool connected)

    function _decodeUdevEnc(raw) {
        if (!raw) return "";
        return String(raw).replace(/\\x([0-9a-fA-F]{2})/g, function(_, h) {
            return String.fromCharCode(parseInt(h, 16));
        });
    }

    function _cleanName(raw) {
        if (!raw) return "Gamepad";
        const s = String(raw).replace(/_/g, " ").replace(/\s+/g, " ").trim();
        return s.length > 0 ? s : "Gamepad";
    }

    function _formatShortName(raw) {
        const clean = _cleanName(raw);
        let s = clean
            .replace(/^Sony Interactive Entertainment\s+/i, "")
            .replace(/\s+Wireless\s+Controller$/i, "")
            .replace(/\s+Wired\s+Controller$/i, "")
            .replace(/\s+USB\s+Controller$/i, "")
            .replace(/\s+Wireless\s+Gamepad$/i, "")
            .replace(/\s+USB\s+Gamepad$/i, "")
            .replace(/\s+Controller$/i, "")
            .replace(/\s+Gamepad$/i, "")
            .replace(/\s+/g, " ")
            .trim();
        return s.length > 0 ? s : clean;
    }

    function _syncDevices() {
        const list = [];
        const keys = Object.keys(_devMap).sort();
        for (let i = 0; i < keys.length; i++) {
            const dev = keys[i];
            const full = _devMap[dev];
            list.push({ id: dev, name: full, shortName: _formatShortName(full) });
        }
        root.devices = list;
    }

    function _emitAdd(dev, rawName) {
        const full = _cleanName(rawName);
        if (_devMap[dev] !== undefined) return;
        _devMap[dev] = full;
        _syncDevices();
        const shortName = _formatShortName(full);
        root.lastName = full;
        root.lastShortName = shortName;
        root.lastConnected = true;
        root.connectionChanged(shortName, true);
    }

    function _emitRemove(dev, fallbackName) {
        const known = _devMap[dev];
        if (known === undefined && !fallbackName) return;
        const full = _cleanName(known || fallbackName);
        if (known !== undefined) {
            delete _devMap[dev];
            _syncDevices();
        }
        const shortName = _formatShortName(full);
        root.lastName = full;
        root.lastShortName = shortName;
        root.lastConnected = false;
        root.connectionChanged(shortName, false);
    }

    function _flushEvent() {
        const ev = _curEvent;
        _curEvent = null;
        if (!ev) return;

        const action = ev.action || "";
        const dev = ev.devname || "";
        if (!/^\/dev\/input\/js\d+$/.test(dev)) return;
        if (action !== "add" && action !== "remove") return;

        const modelEnc = _decodeUdevEnc(ev.modelEnc || "");
        const model = modelEnc || (ev.model || "");

        if (action === "add") {
            if (_devMap[dev] !== undefined) return;
            if (model.trim().length > 0) {
                _emitAdd(dev, model);
            } else {
                _pendingResolve.push(dev);
                _pumpResolve();
            }
        } else if (action === "remove") {
            _emitRemove(dev, model);
        }
    }

    function _pumpResolve() {
        if (resolveProc.running || _pendingResolve.length === 0) return;
        const dev = _pendingResolve.shift();
        const base = dev.substring(dev.lastIndexOf("/") + 1);
        resolveProc._targetDev = dev;
        resolveProc.command = ["sh", "-c", "cat \"/sys/class/input/$1/device/name\" 2>/dev/null || true", "sh", base];
        resolveProc.running = true;
    }

    // Initial scan of already-connected controllers + udevadm availability check
    Process {
        id: initScanProc
        running: true
        command: [
            "sh", "-c",
            "if ! command -v udevadm >/dev/null 2>&1; then echo '__NO_UDEVADM__'; exit 0; fi; " +
            "for js in /sys/class/input/js*; do " +
            "  [ -e \"$js\" ] || continue; " +
            "  dev=\"/dev/input/$(basename \"$js\")\"; " +
            "  name=\"$(cat \"$js/device/name\" 2>/dev/null || true)\"; " +
            "  printf '%s\\t%s\\n' \"$dev\" \"$name\"; " +
            "done"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = text.split("\n");
                for (let i = 0; i < lines.length; i++) {
                    const line = lines[i].trim();
                    if (!line) continue;
                    if (line === "__NO_UDEVADM__") {
                        root.available = false;
                        return;
                    }
                    const tab = line.indexOf("\t");
                    const dev = tab >= 0 ? line.substring(0, tab) : line;
                    const name = tab >= 0 ? line.substring(tab + 1) : "";
                    if (/^\/dev\/input\/js\d+$/.test(dev)) {
                        root._devMap[dev] = root._cleanName(name);
                    }
                }
                root._syncDevices();
                if (root.available) {
                    watchProc.running = true;
                }
            }
        }
    }

    // Fallback sysfs name reader when a udev add event lacks ID_MODEL (e.g. some BT controllers)
    Process {
        id: resolveProc
        property string _targetDev: ""
        stdout: StdioCollector {
            onStreamFinished: {
                if (resolveProc._targetDev) {
                    root._emitAdd(resolveProc._targetDev, text.trim());
                    resolveProc._targetDev = "";
                }
                root._pumpResolve();
            }
        }
    }

    // Event-driven udev monitor (0% CPU while idle)
    Process {
        id: watchProc
        command: ["udevadm", "monitor", "--udev", "--subsystem-match=input", "--property"]
        stdout: SplitParser {
            onRead: data => {
                root._respawnFailures = 0;
                const line = data.trim();
                if (line === "" || line.indexOf("UDEV  [") === 0) {
                    root._flushEvent();
                    if (line.indexOf("UDEV  [") === 0) {
                        root._curEvent = {};
                    }
                    return;
                }
                const eq = line.indexOf("=");
                if (eq <= 0) return;
                if (!root._curEvent) root._curEvent = {};
                const k = line.substring(0, eq);
                const v = line.substring(eq + 1);
                if (k === "ACTION") root._curEvent.action = v;
                else if (k === "DEVNAME") root._curEvent.devname = v;
                else if (k === "ID_MODEL_ENC") root._curEvent.modelEnc = v;
                else if (k === "ID_MODEL") root._curEvent.model = v;
            }
        }
        onExited: {
            root._flushEvent();
            if (!root.available) return;
            root._respawnFailures++;
            if (root._respawnFailures <= 5) {
                respawnTimer.interval = 2000 * root._respawnFailures;
                respawnTimer.restart();
            }
        }
    }

    Timer {
        id: respawnTimer
        interval: 2000
        repeat: false
        onTriggered: if (root.available && !watchProc.running) watchProc.running = true
    }
}
