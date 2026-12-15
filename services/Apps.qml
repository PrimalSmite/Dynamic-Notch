pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// Application service: pinned icons and launch history for ranking.
Singleton {
    id: root

    readonly property string configDir: (Quickshell.env("XDG_CONFIG_HOME") || (Quickshell.env("HOME") + "/.config")) + "/dynamic-notch"
    readonly property string stateDir: (Quickshell.env("XDG_STATE_HOME") || (Quickshell.env("HOME") + "/.local/state")) + "/dynamic-notch"
    readonly property string pinsPath: configDir + "/pins.json"
    readonly property string hiddenPath: configDir + "/hidden-apps.json"
    readonly property string usagePath: stateDir + "/launcher-usage.json"
    readonly property string managedAppImagePrefix: "dynamic-notch-appimage-"
    readonly property string appManagerScript: Qt.resolvedUrl("../scripts/launcher-apps.sh").toString().replace(/^file:\/\//, "")

    property var pinIds: []
    property var hiddenIds: []
    property var userDesktopIds: ({})
    property var usage: ({})
    property bool _pinsLoaded: false
    property bool _pinsDirty: false
    property bool _hiddenDirty: false
    property bool _usageDirty: false

    property bool appImageBusy: false
    property string appImageBusyName: ""
    property var launcherStatus: null
    property var _installQueue: []
    property var _pendingRemoveTarget: null

    readonly property var rawEntries: DesktopEntries.applications.values.filter(e => !e.noDisplay)
    readonly property var allEntries: rawEntries.filter(e => !isHidden(e.id))
    readonly property var hiddenEntries: rawEntries.filter(e => isHidden(e.id))

    onRawEntriesChanged: refreshUserDesktopIds()

    readonly property var pins: {
        const res = [];
        const seen = {};
        const _ = allEntries.length; // dependency on list updates
        for (const id of pinIds) {
            const e = findById(id);
            if (e && !seen[e.id]) {
                seen[e.id] = true;
                res.push(e);
            }
        }
        return res;
    }

    function findById(id) {
        if (!id) return null;
        let e = DesktopEntries.byId(id);
        if (e) return e;
        e = DesktopEntries.heuristicLookup(id);
        if (e) return e;
        const low = id.toLowerCase();
        for (const item of allEntries) {
            if ((item.id && item.id.toLowerCase().indexOf(low) >= 0) ||
                (item.name && item.name.toLowerCase().indexOf(low) >= 0))
                return item;
        }
        return null;
    }

    function _canonicalId(id) {
        if (!id) return "";
        const e = findById(id);
        return (e && e.id) ? e.id : id;
    }

    function isPinned(id) {
        if (!id) return false;
        const canon = _canonicalId(id);
        for (let i = 0; i < pinIds.length; i++) {
            if (pinIds[i] === id || pinIds[i] === canon || _canonicalId(pinIds[i]) === canon)
                return true;
        }
        return false;
    }

    function togglePin(id) {
        if (!id) return;
        const canon = _canonicalId(id);
        const next = [];
        let removed = false;
        for (let i = 0; i < pinIds.length; i++) {
            const cur = pinIds[i];
            if (cur === id || cur === canon || _canonicalId(cur) === canon) {
                removed = true;
            } else {
                next.push(cur);
            }
        }
        if (!removed) next.push(canon);
        _pinsDirty = true;
        pinIds = next;
        savePins();
    }

    function launch(entry) {
        if (!entry) return;
        const id = entry.id || entry.name || "";
        if (id) {
            const u = Object.assign({}, usage);
            u[id] = (u[id] || 0) + 1;
            _usageDirty = true;
            usage = u;
            saveUsage();
        }
        entry.execute();
    }

    function score(entry) {
        if (!entry) return 0;
        const id = entry.id || entry.name || "";
        return usage[id] || 0;
    }

    function savePins() {
        const json = JSON.stringify(pinIds);
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$2.tmp.$$\" && printf '%s' \"$3\" > \"$tmp\" && mv -f \"$tmp\" \"$2\"",
            "_", configDir, pinsPath, json
        ]);
    }

    function saveUsage() {
        const json = JSON.stringify(usage);
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$2.tmp.$$\" && printf '%s' \"$3\" > \"$tmp\" && mv -f \"$tmp\" \"$2\"",
            "_", stateDir, usagePath, json
        ]);
    }

    Process {
        running: true
        command: ["sh", "-c", "[ -f \"$1\" ] && cat \"$1\" 2>/dev/null || true", "_", root.pinsPath]
        stdout: StdioCollector {
            onStreamFinished: {
                root._pinsLoaded = true;
                if (root._pinsDirty) return;
                const t = text.trim();
                if (!t) return;
                try {
                    const arr = JSON.parse(t);
                    if (Array.isArray(arr)) root.pinIds = arr;
                } catch (e) {}
            }
        }
    }

    Process {
        running: true
        command: ["sh", "-c", "[ -f \"$1\" ] && cat \"$1\" 2>/dev/null || true", "_", root.usagePath]
        stdout: StdioCollector {
            onStreamFinished: {
                if (root._usageDirty) return;
                const t = text.trim();
                if (!t) return;
                try {
                    const obj = JSON.parse(t);
                    if (obj && typeof obj === "object") root.usage = obj;
                } catch (e) {}
            }
        }
    }

    function _normId(id) {
        if (!id) return "";
        return String(id).replace(/\.desktop$/i, "");
    }

    function isHidden(id) {
        const norm = _normId(id);
        if (!norm) return false;
        for (let i = 0; i < hiddenIds.length; i++) {
            if (_normId(hiddenIds[i]) === norm) return true;
        }
        return false;
    }

    function saveHidden() {
        const json = JSON.stringify(hiddenIds);
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$2.tmp.$$\" && printf '%s' \"$3\" > \"$tmp\" && mv -f \"$tmp\" \"$2\"",
            "_", configDir, hiddenPath, json
        ]);
    }

    function _setLauncherStatus(obj) {
        launcherStatus = obj;
        if (obj) statusDismissTimer.restart();
        else statusDismissTimer.stop();
    }

    function dismissLauncherStatus() {
        _setLauncherStatus(null);
    }

    function hideApp(entry) {
        if (!entry || !entry.id) return;
        const norm = _normId(entry.id);
        if (!norm || norm === "dynamic-notch-settings" || isHidden(norm)) return;
        const next = hiddenIds.slice();
        next.push(norm);
        _hiddenDirty = true;
        hiddenIds = next;
        saveHidden();

        if (isPinned(entry.id)) {
            togglePin(entry.id);
        }

        _setLauncherStatus({
            ok: true,
            action: "hidden",
            id: norm,
            name: entry.name || norm
        });
    }

    function unhideApp(id) {
        const norm = _normId(id);
        if (!norm) return;
        const next = hiddenIds.filter(item => _normId(item) !== norm);
        if (next.length === hiddenIds.length) return;
        _hiddenDirty = true;
        hiddenIds = next;
        saveHidden();
        if (launcherStatus && launcherStatus.action === "hidden" && _normId(launcherStatus.id) === norm) {
            dismissLauncherStatus();
        }
    }

    function unhideAll() {
        if (hiddenIds.length === 0) return;
        _hiddenDirty = true;
        hiddenIds = [];
        saveHidden();
        if (launcherStatus && launcherStatus.action === "hidden") {
            dismissLauncherStatus();
        }
    }

    function isManagedAppImage(entry) {
        if (!entry || !entry.id) return false;
        return _normId(entry.id).indexOf(managedAppImagePrefix) === 0;
    }

    function isUserDeletable(entry) {
        if (!entry || !entry.id) return false;
        const norm = _normId(entry.id);
        if (!norm || norm === "dynamic-notch-settings") return false;
        if (isManagedAppImage(entry)) return true;
        return userDesktopIds[norm] === true;
    }

    function refreshUserDesktopIds() {
        if (!userListProc.running) userListProc.running = true;
    }

    function extractAppImagePaths(urls) {
        const out = [];
        if (!urls || urls.length === undefined) return out;
        const rejectExt = /\.(png|jpe?g|gif|webp|svg|bmp|ico|txt|md|pdf|docx?|xlsx?|pptx?|zip|tar|gz|xz|bz2|7z|rar|mp[34]|mkv|avi|mov|wav|flac|ogg|json|ya?ml|toml|xml|html?|css|js|qml|desktop)$/i;
        for (let i = 0; i < urls.length; i++) {
            const raw = String(urls[i] || "");
            let path = "";
            if (raw.indexOf("file://") === 0) {
                path = decodeURIComponent(raw.slice(7));
            } else if (raw.indexOf("/") === 0) {
                path = raw;
            }
            if (!path || path.endsWith("/")) continue;
            const base = path.split("/").pop() || "";
            if (!base) continue;
            if (/\.(appimage|sh|run|bin)$/i.test(base) || !rejectExt.test(base)) {
                out.push(path);
            }
        }
        return out;
    }

    function installAppImages(paths) {
        if (!paths || paths.length === 0) return;
        const next = _installQueue.slice();
        for (let i = 0; i < paths.length; i++) {
            if (paths[i]) next.push(paths[i]);
        }
        _installQueue = next;
        _pumpInstallQueue();
    }

    function _pumpInstallQueue() {
        if (installProc.running || _installQueue.length === 0) return;
        const next = _installQueue[0];
        _installQueue = _installQueue.slice(1);
        const parts = next.split("/");
        appImageBusy = true;
        appImageBusyName = parts[parts.length - 1] || "AppImage";
        installProc.command = [appManagerScript, "install", next];
        installProc.running = true;
    }

    function launchFromStatus(status) {
        if (!status) return;
        const entry = status.id ? findById(status.id) : null;
        if (entry) {
            launch(entry);
            return;
        }
        if (status.exec) {
            Quickshell.execDetached([status.exec]);
        }
    }

    function removeApp(entry) {
        if (!entry || !entry.id || removeProc.running) return;
        const norm = _normId(entry.id);
        _pendingRemoveTarget = { id: norm, name: entry.name || norm };
        removeProc.command = [appManagerScript, "remove", norm];
        removeProc.running = true;
    }

    Timer {
        id: statusDismissTimer
        interval: 6000
        repeat: false
        onTriggered: root.launcherStatus = null
    }

    Process {
        running: true
        command: ["sh", "-c", "[ -f \"$1\" ] && cat \"$1\" 2>/dev/null || true", "_", root.hiddenPath]
        stdout: StdioCollector {
            onStreamFinished: {
                if (root._hiddenDirty) return;
                const t = text.trim();
                if (!t) return;
                try {
                    const arr = JSON.parse(t);
                    if (Array.isArray(arr)) root.hiddenIds = arr;
                } catch (e) {}
            }
        }
    }

    Process {
        id: userListProc
        running: true
        command: [root.appManagerScript, "list-user"]
        stdout: StdioCollector {
            onStreamFinished: {
                const map = {};
                const lines = text.split(/\r?\n/);
                for (let i = 0; i < lines.length; i++) {
                    const id = root._normId(lines[i].trim());
                    if (id) map[id] = true;
                }
                root.userDesktopIds = map;
            }
        }
    }

    Process {
        id: installProc
        running: false
        stdout: StdioCollector {
            onStreamFinished: {
                const t = text.trim();
                let res = null;
                try {
                    if (t) res = JSON.parse(t);
                } catch (e) {}
                if (res && res.ok) {
                    if (root.isHidden(res.id)) root.unhideApp(res.id);
                    root._setLauncherStatus(res);
                    root.refreshUserDesktopIds();
                } else {
                    root._setLauncherStatus({
                        ok: false,
                        action: "error",
                        error: (res && res.error) ? res.error : ("Failed to install " + root.appImageBusyName)
                    });
                }
                root.appImageBusy = false;
                root.appImageBusyName = "";
                root._pumpInstallQueue();
            }
        }
    }

    Process {
        id: removeProc
        running: false
        stdout: StdioCollector {
            onStreamFinished: {
                const target = root._pendingRemoveTarget;
                root._pendingRemoveTarget = null;
                const t = text.trim();
                let res = null;
                try {
                    if (t) res = JSON.parse(t);
                } catch (e) {}
                if (res && res.ok && target) {
                    if (root.isPinned(target.id)) root.togglePin(target.id);
                    if (root.isHidden(target.id)) root.unhideApp(target.id);
                    root.refreshUserDesktopIds();
                    root._setLauncherStatus({
                        ok: true,
                        action: "removed",
                        id: target.id,
                        name: target.name
                    });
                } else {
                    root._setLauncherStatus({
                        ok: false,
                        action: "error",
                        error: (res && res.error) ? res.error : "Failed to remove application"
                    });
                }
            }
        }
    }
}
