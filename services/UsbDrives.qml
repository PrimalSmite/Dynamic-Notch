pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Tracks USB mass-storage connection & disconnection via udev (0% idle CPU).
// Covers flash drives, USB card readers (with media) and external USB drives.
// Only block devices attached over USB are reported; SATA/NVMe/eMMC are ignored.
Singleton {
    id: root

    // [{ id: "/dev/sdb", name: "SanDisk Ultra" }]
    property var devices: []
    readonly property int count: devices.length
    readonly property bool connected: count > 0

    property string lastName: ""
    property bool lastConnected: false
    property bool available: true

    // "/dev/sdb" -> display name (label, model or "USB Drive")
    property var _devMap: ({})
    // "/dev/sdb" -> { model, label } while the plug burst is being coalesced
    property var _pending: ({})
    property var _curEvent: null
    property int _respawnFailures: 0

    signal driveChanged(string name, bool connected)

    // Wait for partition events so a filesystem label can be used as the display name.
    readonly property int debounceMs: 350

    function _decodeUdevEnc(raw) {
        if (!raw) return "";
        return String(raw).replace(/\\x([0-9a-fA-F]{2})/g, function(_, h) {
            return String.fromCharCode(parseInt(h, 16));
        });
    }

    function _cleanText(raw) {
        if (!raw) return "";
        return String(raw).replace(/_/g, " ").replace(/\s+/g, " ").trim();
    }

    function _cleanName(raw) {
        const s = _cleanText(raw);
        return s.length > 0 ? s : "USB Drive";
    }

    // "/dev/sdb1" -> "/dev/sdb"; partition-level events never trigger an ILA on their own
    function _parentDev(dev) {
        return String(dev).replace(/p\d+$/, "").replace(/\d+$/, "");
    }

    // Fallback for remove events that omit DEVNAME
    function _devFromPath(path) {
        if (!path) return "";
        const base = String(path).split("/").pop();
        return base ? ("/dev/" + base) : "";
    }

    function _isUsb(ev) {
        if (!ev) return false;
        if (ev.bus === "usb") return true;
        return (ev.devpath || "").indexOf("/usb") !== -1;
    }

    function _syncDevices() {
        const list = [];
        const keys = Object.keys(_devMap).sort();
        for (let i = 0; i < keys.length; i++) {
            list.push({ id: keys[i], name: _devMap[keys[i]] });
        }
        root.devices = list;
    }

    function _commit(dev) {
        if (_pending[dev] === undefined) return;
        const p = _pending[dev];
        delete _pending[dev];
        if (_devMap[dev] !== undefined) return;
        const name = p.label || p.model || "USB Drive";
        _devMap[dev] = name;
        _syncDevices();
        root.lastName = name;
        root.lastConnected = true;
        root.driveChanged(name, true);
    }

    function _flushEvent() {
        const ev = _curEvent;
        _curEvent = null;
        if (!ev) return;

        const action = ev.action || "";
        if (action !== "add" && action !== "remove") return;

        // DEVNAME is normally "/dev/sdb"; fall back to DEVPATH (remove events are sparse)
        let dev = ev.devname || "";
        if (dev.indexOf("/dev/") !== 0) {
            const fromPath = _devFromPath(ev.devpath);
            if (fromPath !== "") dev = fromPath;
            else if (dev !== "") dev = "/dev/" + dev;
        }
        if (!dev || dev.indexOf("/dev/") !== 0) return;
        const devtype = ev.devtype || "";

        if (action === "add") {
            // Partition event: enrich the parent disk with its filesystem label
            if (devtype === "partition") {
                const parent = _parentDev(dev);
                if (_pending[parent] !== undefined) {
                    const label = _cleanText(_decodeUdevEnc(ev.labelEnc || ev.label || ""));
                    if (label !== "") _pending[parent].label = label;
                    addTimer.restart();
                }
                return;
            }
            if (devtype !== "disk") return;
            if (!_isUsb(ev)) return;
            if (ev.cdrom === "1") return;          // USB optical drives are not flash drives
            if (_devMap[dev] !== undefined || _pending[dev] !== undefined) return;
            _pending[dev] = {
                model: _cleanText(_decodeUdevEnc(ev.modelEnc || ev.model || "")),
                label: _cleanText(_decodeUdevEnc(ev.labelEnc || ev.label || ""))
            };
            addTimer.restart();
            return;
        }

        // remove: udev does not expose ID_* after rule processing, so rely on the known map
        if (_pending[dev] !== undefined) delete _pending[dev];
        const known = _devMap[dev];
        if (known === undefined) return;
        delete _devMap[dev];
        _syncDevices();
        root.lastName = known;
        root.lastConnected = false;
        root.driveChanged(known, false);
    }

    function _flushPending() {
        const devs = Object.keys(_pending);
        if (devs.length === 0) return;
        if (sizeProc.running) {
            addTimer.restart();
            return;
        }
        sizeProc._devs = devs;
        sizeProc.command = ["sh", "-c",
            "for d in \"$@\"; do " +
            "  n=${d##*/}; " +
            "  if [ ! -e \"/sys/block/$n\" ]; then printf '%s\\t0\\n' \"$d\"; continue; fi; " +
            "  s=$(cat \"/sys/block/$n/size\" 2>/dev/null); [ -n \"$s\" ] || s=1; " +
            "  printf '%s\\t%s\\n' \"$d\" \"$s\"; " +
            "done", "sh"].concat(devs);
        sizeProc.running = true;
    }

    // Initial scan of already-attached drives + udevadm availability check.
    // Seeds the map only; no ILA is shown for devices present at startup.
    Process {
        id: initScanProc
        running: true
        command: [
            "sh", "-c",
            "if ! command -v udevadm >/dev/null 2>&1; then echo '__NO_UDEVADM__'; exit 0; fi; " +
            "for d in /sys/block/*; do " +
            "  [ -e \"$d\" ] || continue; " +
            "  case \"$(basename \"$d\")\" in sr*) continue;; esac; " +
            "  case \"$(readlink -f \"$d/device\" 2>/dev/null)\" in *\"/usb\"*) ;; *) continue;; esac; " +
            "  s=$(cat \"$d/size\" 2>/dev/null); [ -n \"$s\" ] || continue; " +
            "  [ \"$s\" -gt 0 ] 2>/dev/null || continue; " +
            "  m=$(cat \"$d/device/model\" 2>/dev/null | tr '\\n' ' '); " +
            "  printf '%s\\t%s\\n' \"/dev/$(basename \"$d\")\" \"$m\"; " +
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
                    if (dev.indexOf("/dev/") === 0) {
                        root._devMap[dev] = root._cleanName(name);
                    }
                }
                root._syncDevices();
                if (root.available) watchProc.running = true;
            }
        }
    }

    // Resolves media size so empty card readers / already-ejected devices are not reported.
    Process {
        id: sizeProc
        property var _devs: []
        stdout: StdioCollector {
            onStreamFinished: {
                const sizes = ({});
                const lines = text.split("\n");
                for (let i = 0; i < lines.length; i++) {
                    const line = lines[i].trim();
                    if (!line) continue;
                    const tab = line.indexOf("\t");
                    if (tab < 0) continue;
                    const dev = line.substring(0, tab);
                    const size = parseInt(line.substring(tab + 1), 10);
                    sizes[dev] = isNaN(size) ? 1 : size;
                }
                const batch = sizeProc._devs;
                sizeProc._devs = [];
                for (let i = 0; i < batch.length; i++) {
                    const dev = batch[i];
                    if (root._pending[dev] === undefined) continue;
                    const size = sizes[dev];
                    if (size === undefined || size > 0) root._commit(dev);
                    else delete root._pending[dev];
                }
            }
        }
    }

    Timer {
        id: addTimer
        interval: root.debounceMs
        repeat: false
        onTriggered: root._flushPending()
    }

    // Event-driven udev monitor (0% CPU while idle)
    Process {
        id: watchProc
        command: ["udevadm", "monitor", "--udev", "--subsystem-match=block", "--property"]
        stdout: SplitParser {
            onRead: data => {
                root._respawnFailures = 0;
                const line = data.trim();
                if (line === "" || line.indexOf("UDEV  [") === 0) {
                    eventFlushTimer.stop();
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
                else if (k === "DEVTYPE") root._curEvent.devtype = v;
                else if (k === "DEVNAME") root._curEvent.devname = v;
                else if (k === "DEVPATH") root._curEvent.devpath = v;
                else if (k === "ID_BUS") root._curEvent.bus = v;
                else if (k === "ID_MODEL_ENC") root._curEvent.modelEnc = v;
                else if (k === "ID_MODEL") root._curEvent.model = v;
                else if (k === "ID_FS_LABEL_ENC") root._curEvent.labelEnc = v;
                else if (k === "ID_FS_LABEL") root._curEvent.label = v;
                else if (k === "ID_CDROM") root._curEvent.cdrom = v;
                // udevadm prints no separator between events, so an event must be
                // flushed by idle timeout; otherwise the final unplug event would
                // sit buffered until the next device event (delayed Disconnected ILA).
                eventFlushTimer.restart();
            }
        }
        onExited: {
            eventFlushTimer.stop();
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
        id: eventFlushTimer
        interval: 100
        repeat: false
        onTriggered: root._flushEvent()
    }

    Timer {
        id: respawnTimer
        interval: 2000
        repeat: false
        onTriggered: if (root.available && !watchProc.running) watchProc.running = true
    }
}
