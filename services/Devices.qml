pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Unified udev hotplug device tracker (0% idle CPU).
// Driven declaratively by DeviceTypes.types — one udevadm monitor for all subsystems.
Singleton {
    id: root

    // [{ id: "/dev/...", kind: "gamepad"|"usb"|..., name: "...", icon: "..." }]
    property var devices: []
    readonly property int count: devices.length
    readonly property bool connected: count > 0

    property var lastEvent: ({ kind: "", id: "", name: "", icon: "", connected: false })
    property bool available: true
    readonly property var types: DeviceTypes.types

    // id -> { kind, name, rawName, icon }
    property var _devMap: ({})
    // id -> { kind, handler, name, data, readyAt }
    property var _pending: ({})
    // Queued prepare batches: [{ kind, handler, devs }]
    property var _prepareQueue: []
    property var _curEvent: null
    property int _respawnFailures: 0

    signal deviceChanged(string kind, string name, bool connected, string icon, string id)

    function typeInfo(kind) {
        const list = DeviceTypes.types;
        for (let i = 0; i < list.length; i++) {
            if (list[i].kind === kind) return list[i];
        }
        return null;
    }

    function devicesOf(kind) {
        const out = [];
        for (let i = 0; i < devices.length; i++) {
            if (devices[i].kind === kind) out.push(devices[i]);
        }
        return out;
    }

    function countOf(kind) {
        let n = 0;
        for (let i = 0; i < devices.length; i++) {
            if (devices[i].kind === kind) n++;
        }
        return n;
    }

    function isConnected(kind) {
        return countOf(kind) > 0;
    }

    function openDevice(kind, id) {
        const handler = typeInfo(kind);
        if (!handler || typeof handler.openCommand !== "function" || !id) return;
        Quickshell.execDetached(handler.openCommand(id));
    }

    function _formatDisplayName(handler, rawName) {
        const h = DeviceTypes.helpers;
        if (handler && typeof handler.formatName === "function") {
            return handler.formatName(rawName, h);
        }
        return h.cleanText(rawName) || (handler ? handler.label : "Device");
    }

    function _syncDevices() {
        const list = [];
        const keys = Object.keys(_devMap).sort();
        for (let i = 0; i < keys.length; i++) {
            const id = keys[i];
            const entry = _devMap[id];
            list.push({ id: id, kind: entry.kind, name: entry.name, icon: entry.icon });
        }
        root.devices = list;
    }

    function _commit(id, handler, rawName) {
        if (_devMap[id] !== undefined) return;
        const displayName = _formatDisplayName(handler, rawName);
        const icon = handler ? handler.icon : "usb";
        const kind = handler ? handler.kind : "";
        _devMap[id] = { kind: kind, name: displayName, rawName: rawName || displayName, icon: icon };
        _syncDevices();
        root.lastEvent = { kind: kind, id: id, name: displayName, icon: icon, connected: true };
        root.deviceChanged(kind, displayName, true, icon, id);
    }

    function _emitRemove(id, handler, fallbackName) {
        const known = _devMap[id];
        if (known === undefined && !fallbackName) return;
        const kind = known ? known.kind : (handler ? handler.kind : "");
        const icon = known ? known.icon : (handler ? handler.icon : "usb");
        const displayName = known ? known.name : _formatDisplayName(handler, fallbackName);
        if (known !== undefined) {
            delete _devMap[id];
            _syncDevices();
        }
        root.lastEvent = { kind: kind, id: id, name: displayName, icon: icon, connected: false };
        root.deviceChanged(kind, displayName, false, icon, id);
    }

    function _scheduleDebounce() {
        const now = Date.now();
        let earliest = -1;
        const keys = Object.keys(_pending);
        for (let i = 0; i < keys.length; i++) {
            const p = _pending[keys[i]];
            if (p.preparing) continue;
            if (earliest < 0 || p.readyAt < earliest) earliest = p.readyAt;
        }
        if (earliest < 0) {
            debounceTimer.stop();
            return;
        }
        debounceTimer.interval = Math.max(10, earliest - now);
        debounceTimer.restart();
    }

    function _flushPending() {
        const now = Date.now();
        const byKind = ({});
        const keys = Object.keys(_pending);

        for (let i = 0; i < keys.length; i++) {
            const id = keys[i];
            const p = _pending[id];
            if (p.preparing || p.readyAt > now) continue;

            if (!p.needsPrepare || typeof p.handler.prepareCommand !== "function") {
                delete _pending[id];
                _commit(id, p.handler, p.name);
                continue;
            }
            p.preparing = true;
            if (!byKind[p.kind]) byKind[p.kind] = { kind: p.kind, handler: p.handler, devs: [] };
            byKind[p.kind].devs.push(id);
        }

        const kinds = Object.keys(byKind);
        for (let i = 0; i < kinds.length; i++) {
            _prepareQueue.push(byKind[kinds[i]]);
        }
        _pumpPrepare();
        _scheduleDebounce();
    }

    function _pumpPrepare() {
        if (prepareProc.running || _prepareQueue.length === 0) return;
        const batch = _prepareQueue.shift();
        prepareProc._batch = batch;
        prepareProc.command = batch.handler.prepareCommand(batch.devs);
        prepareProc.running = true;
    }

    function _flushEvent() {
        const ev = _curEvent;
        _curEvent = null;
        if (!ev) return;

        const action = ev.ACTION || "";
        if (action !== "add" && action !== "remove") return;

        const h = DeviceTypes.helpers;
        const list = DeviceTypes.types;

        if (action === "add") {
            // Give registered types a chance to enrich an already-pending device (e.g. partition label).
            for (let i = 0; i < list.length; i++) {
                const t = list[i];
                if (typeof t.enrichPending === "function" && t.enrichPending(ev, _pending, h)) {
                    const now = Date.now();
                    const pKeys = Object.keys(_pending);
                    for (let j = 0; j < pKeys.length; j++) {
                        const p = _pending[pKeys[j]];
                        if (p.kind === t.kind && !p.preparing) {
                            p.readyAt = now + (t.debounceMs || 0);
                        }
                    }
                    _scheduleDebounce();
                    return;
                }
            }

            for (let i = 0; i < list.length; i++) {
                const t = list[i];
                if (ev.SUBSYSTEM && t.subsystem && ev.SUBSYSTEM !== t.subsystem) continue;
                const matched = t.matchAdd(ev, h);
                if (!matched || !matched.id) continue;
                if (_devMap[matched.id] !== undefined || _pending[matched.id] !== undefined) return;

                const delay = t.debounceMs || 0;
                if (delay === 0 && !matched.needsPrepare) {
                    _commit(matched.id, t, matched.name);
                } else {
                    _pending[matched.id] = {
                        kind: t.kind,
                        handler: t,
                        name: matched.name || "",
                        data: matched.data || ({}),
                        needsPrepare: !!matched.needsPrepare,
                        preparing: false,
                        readyAt: Date.now() + delay
                    };
                    _scheduleDebounce();
                }
                return;
            }
            return;
        }

        // remove
        for (let i = 0; i < list.length; i++) {
            const t = list[i];
            if (ev.SUBSYSTEM && t.subsystem && ev.SUBSYSTEM !== t.subsystem) continue;
            const matched = t.matchRemove(ev, h);
            if (!matched || !matched.id) continue;
            if (_pending[matched.id] !== undefined) delete _pending[matched.id];
            if (_devMap[matched.id] !== undefined || matched.fallbackName) {
                _emitRemove(matched.id, t, matched.fallbackName || "");
                return;
            }
        }
    }

    function _buildInitScanCommand() {
        let script = "if ! command -v udevadm >/dev/null 2>&1; then echo '__NO_UDEVADM__'; exit 0; fi; ";
        const list = DeviceTypes.types;
        for (let i = 0; i < list.length; i++) {
            if (list[i].initScanCmd) script += list[i].initScanCmd + " ";
        }
        return ["sh", "-c", script];
    }

    function _buildWatchCommand() {
        const cmd = ["udevadm", "monitor", "--udev", "--property"];
        const seen = ({});
        const list = DeviceTypes.types;
        for (let i = 0; i < list.length; i++) {
            const sub = list[i].subsystem;
            if (sub && !seen[sub]) {
                seen[sub] = true;
                cmd.push("--subsystem-match=" + sub);
            }
        }
        return cmd;
    }

    // Initial scan of already-connected devices + udevadm availability check
    Process {
        id: initScanProc
        running: true
        command: root._buildInitScanCommand()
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
                    const parts = line.split("\t");
                    if (parts.length < 2) continue;
                    const kind = parts[0];
                    const id = parts[1];
                    const rawName = parts.slice(2).join("\t");
                    const handler = root.typeInfo(kind);
                    if (!handler || !id) continue;
                    root._devMap[id] = {
                        kind: kind,
                        name: root._formatDisplayName(handler, rawName),
                        rawName: rawName,
                        icon: handler.icon
                    };
                }
                root._syncDevices();
                if (root.available) watchProc.running = true;
            }
        }
    }

    // Queued async resolver/validator (e.g. sysfs name fallback, USB block size check)
    Process {
        id: prepareProc
        property var _batch: null
        stdout: StdioCollector {
            onStreamFinished: {
                const batch = prepareProc._batch;
                prepareProc._batch = null;
                if (batch) {
                    const values = ({});
                    const lines = text.split("\n");
                    for (let i = 0; i < lines.length; i++) {
                        const line = lines[i].trim();
                        if (!line) continue;
                        const tab = line.indexOf("\t");
                        if (tab < 0) continue;
                        values[line.substring(0, tab)] = line.substring(tab + 1);
                    }
                    const h = DeviceTypes.helpers;
                    const handler = batch.handler;
                    for (let i = 0; i < batch.devs.length; i++) {
                        const id = batch.devs[i];
                        const entry = root._pending[id];
                        if (!entry) continue;
                        delete root._pending[id];
                        const val = values[id] !== undefined ? values[id] : "";
                        let keep = true;
                        if (typeof handler.onPrepared === "function") {
                            keep = handler.onPrepared(entry, val, h) !== false;
                        }
                        if (keep) root._commit(id, handler, entry.name);
                    }
                }
                root._pumpPrepare();
            }
        }
    }

    Timer {
        id: debounceTimer
        repeat: false
        onTriggered: root._flushPending()
    }

    // Single event-driven udev monitor for all registered subsystems (0% idle CPU)
    Process {
        id: watchProc
        command: root._buildWatchCommand()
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
                root._curEvent[line.substring(0, eq)] = line.substring(eq + 1);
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
