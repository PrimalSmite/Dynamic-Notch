pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Clipboard service based on cliphist + wl-paste.
// Synchronizes history in memory, generates image previews, and provides instant data to the panel.
Singleton {
    id: root

    property var entries: []
    readonly property int count: entries.length
    property bool pending: false
    property int activeConsumers: 0
    readonly property bool surfaceOpen: activeConsumers > 0
    property bool dirty: true
    property var delQueue: []
    property bool _watchPrimed: false
    property bool available: true
    property int _respawnFailures: 0
    property int _gen: 0
    property double _suppressUntilMs: 0
    property string lastKind: "text"
    property string lastPreview: ""
    property string lastUrl: ""
    property string lastColorHex: ""
    // Re-copy promotion state: cliphist keeps the old row when the same content
    // is copied again, so the stale id is pruned once the new top row shows up.
    property string _promoteId: ""
    property string _promotePreview: ""

    signal copied()

    function suppressCopied(ms) {
        const until = Date.now() + Math.max(0, ms || 1500);
        if (until > _suppressUntilMs) _suppressUntilMs = until;
    }

    readonly property string thumbDir: (Quickshell.env("XDG_CACHE_HOME") || (Quickshell.env("HOME") + "/.cache")) + "/dynamic-notch/cliphist-thumbs/"
    readonly property string thumbScript: {
        const raw = Qt.resolvedUrl("../scripts/cliphist-thumbs.sh").toString();
        const path = raw.startsWith("file://") ? raw.substring(7) : raw;
        try { return decodeURIComponent(path); } catch (e) { return path; }
    }

    // Check required binaries once on startup so missing tools do not cause infinite respawn loops
    Process {
        id: depCheckProc
        running: true
        command: ["sh", "-c", "command -v cliphist >/dev/null 2>&1 && command -v wl-paste >/dev/null 2>&1 && echo OK || echo MISSING"]
        stdout: StdioCollector {
            onStreamFinished: {
                if (text.trim() === "OK") {
                    root.available = true;
                    watchProc.running = true;
                    root.refresh();
                } else {
                    root.available = false;
                }
            }
        }
    }

    function refresh() {
        if (!available) return;
        dirty = false;
        if (thumbProc.running || listProc.running || delProc.running || wipeProc.running || delQueue.length) {
            pending = true;
            return;
        }
        thumbProc.running = true;
    }

    function copy(entry) {
        if (!available || !entry || !/^\d+$/.test(String(entry.id)))
            return;
        suppressCopied(1500);
        _promoteId = String(entry.id);
        _promotePreview = String(entry.preview || "");
        // Move the row to the top immediately; the cliphist refresh below keeps
        // the persisted order in sync.
        promote(entry);
        // Optimistic feedback: the panel closes and the OSD shows before the
        // fresh copy is registered by cliphist.
        lastKind = entry.isImage ? "image" : "text";
        lastUrl = "";
        lastColorHex = "";
        lastPreview = entry.isImage ? "Image Copied"
            : (String(entry.text || "").length > 18 ? (String(entry.text).slice(0, 17).trim() + "…") : String(entry.text || ""));
        copied();
        Quickshell.execDetached(["sh", "-c", "printf '%s' \"$1\" | cliphist decode | wl-copy", "_", String(entry.id)]);
        promoteTimer.restart();
    }

    function promote(entry) {
        if (!entry || entries.length === 0)
            return;
        const id = String(entry.id);
        if (String(entries[0].id) === id)
            return;
        const kept = [entry];
        for (let i = 0; i < entries.length; i++) {
            if (String(entries[i].id) !== id)
                kept.push(entries[i]);
        }
        entries = kept;
    }

    // cliphist stores every copy as a new entry, so re-copying an old item would
    // leave the original behind as a duplicate. Drop the stale row once the fresh
    // copy is registered at the top.
    function flushPromotion(list) {
        const stale = _promoteId;
        const preview = _promotePreview;
        _promoteId = "";
        _promotePreview = "";
        if (!stale || !list || list.length === 0)
            return;
        if (String(list[0].id) === stale)
            return;
        if (String(list[0].preview) !== preview)
            return;
        for (let i = 0; i < list.length; i++) {
            if (String(list[i].id) === stale) {
                remove(list[i]);
                return;
            }
        }
    }

    function remove(entry) {
        if (!available || !entry)
            return;
        const id = String(entry.id);
        if (!/^\d+$/.test(id))
            return;
        const kept = [];
        for (let i = 0; i < entries.length; i++) {
            if (entries[i].id !== id)
                kept.push(entries[i]);
        }
        entries = kept;
        delQueue.push(id);
        pumpDeletes();
    }

    function pumpDeletes() {
        if (delProc.running || !delQueue.length)
            return;
        const id = delQueue.shift();
        delProc.command = ["sh", "-c", "printf '%s' \"$1\" | cliphist delete", "_", id];
        delProc.running = true;
    }

    function wipe() {
        if (!available) return;
        _gen++;
        delQueue = [];
        pending = false;
        delProc.running = false;
        thumbProc.running = false;
        listProc.running = false;
        entries = [];
        wipeProc.running = false;
        wipeProc.running = true;
    }

    Process {
        id: delProc
        onExited: {
            if (root.delQueue.length) {
                root.pumpDeletes();
            } else if (root.surfaceOpen) {
                root.pending = false;
                root.refresh();
            } else {
                root.dirty = true;
            }
        }
    }

    Process {
        id: watchProc
        command: ["wl-paste", "--watch", "echo", "x"]
        running: false
        stdout: SplitParser {
            onRead: {
                root._respawnFailures = 0;
                if (!root._watchPrimed) {
                    root._watchPrimed = true;
                } else if (Date.now() >= root._suppressUntilMs) {
                    inspectProc.running = false;
                    inspectProc.running = true;
                }
                if (root.surfaceOpen)
                    debounce.restart();
                else
                    root.dirty = true;
            }
        }
        onExited: {
            root._watchPrimed = false;
            if (!root.available) return;
            if (root._respawnFailures < 5) {
                root._respawnFailures++;
                respawn.interval = Math.min(30000, 2000 * Math.pow(2, root._respawnFailures - 1));
                respawn.restart();
            }
        }
    }

    Process {
        id: inspectProc
        command: [
            "sh", "-c",
            "TYPES=$(wl-paste --list-types 2>/dev/null); " +
            "if printf '%s\\n' \"$TYPES\" | grep -qiE '^(x-kde-passwordManagerHint|application/x-nspasteboard-concealed-type)$'; then echo 'SECRET'; exit 0; fi; " +
            "if printf '%s' \"$TYPES\" | grep -qiE '^image/'; then echo 'IMG'; exit 0; fi; " +
            "TXT=$(wl-paste --no-newline 2>/dev/null | head -c 512 | tr '\\r\\n\\t' '   '); " +
            "printf 'TXT:%s\\n' \"$TXT\""
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const out = text.trim();
                if (out === "SECRET") {
                    root.lastKind = "text";
                    root.lastUrl = "";
                    root.lastColorHex = "";
                    root.lastPreview = "";
                    return;
                }
                if (out === "IMG") {
                    root.lastKind = "image";
                    root.lastUrl = "";
                    root.lastColorHex = "";
                    root.lastPreview = "Image Copied";
                } else if (out.indexOf("TXT:") === 0) {
                    const s = out.slice(4).trim();
                    if (/^#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$/.test(s)) {
                        root.lastKind = "color";
                        root.lastUrl = "";
                        root.lastColorHex = s.slice(0, 7);
                        root.lastPreview = s.toUpperCase();
                    } else if (/^https?:\/\/[^\s<>"]+$/i.test(s)) {
                        root.lastKind = "url";
                        root.lastUrl = s;
                        root.lastColorHex = "";
                        const host = s.replace(/^https?:\/\/(?:www\.)?/i, "").split(/[\/?#]/)[0];
                        root.lastPreview = host.slice(0, 22);
                    } else {
                        root.lastKind = "text";
                        root.lastUrl = "";
                        root.lastColorHex = "";
                        root.lastPreview = s.length > 18 ? (s.slice(0, 17).trim() + "…") : s;
                    }
                } else {
                    root.lastKind = "text";
                    root.lastUrl = "";
                    root.lastColorHex = "";
                    root.lastPreview = "";
                }
                root.copied();
            }
        }
    }

    Timer {
        id: respawn
        interval: 2000
        onTriggered: if (root.available) watchProc.running = true
    }

    Timer {
        id: debounce
        interval: 300
        onTriggered: if (root.surfaceOpen) root.refresh()
    }

    // Give wl-copy + the cliphist watcher time to register the new entry, then
    // re-read the history so the promoted item is really first.
    Timer {
        id: promoteTimer
        interval: 900
        onTriggered: {
            if (root.surfaceOpen) {
                root.pending = false;
                root.refresh();
            } else {
                root.dirty = true;
            }
        }
    }

    Process {
        id: wipeProc
        command: ["cliphist", "wipe"]
        onExited: {
            if (root.surfaceOpen) {
                root.pending = false;
                root.refresh();
            } else {
                root.dirty = true;
                // Prune cached thumbnail files immediately after wipe even when panel is closed.
                thumbProc.running = false;
                thumbProc.running = true;
            }
        }
    }

    Process {
        id: thumbProc
        command: ["sh", root.thumbScript]
        onExited: {
            thumbExistsProc.command = ["sh", "-c", "ls -1 " + "'" + root.thumbDir + "'" + " 2>/dev/null || true"];
            thumbExistsProc.running = true;
            listProc._runGen = root._gen;
            listProc.running = true;
        }
    }

    // Largest cliphist id whose thumbnail PNG is already materialized in the cache
    // directory. Read once per generation pass; -1 means "unknown, keep all".
    property int thumbReadyId: -1

    // Existence check for cached thumbnails runs asynchronously through a process,
    // so re-scan the cache after each thumbnail pass (see thumbScan).
    Process {
        id: thumbExistsProc
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = String(text).split("\n");
                let max = -1;
                for (let i = 0; i < lines.length; i++) {
                    const im = /^(\d+)\.png$/.exec(lines[i].trim());
                    if (im !== null && Number(im[1]) > max)
                        max = Number(im[1]);
                }
                root.thumbReadyId = max;
            }
        }
    }

    // Only hand the panel a thumbnail URL when the file is very likely present:
    // cliphist ids grow monotonically and the thumbnail script warms a whole
    // snapshot per run, so ids above the newest cached thumb are still pending.
    // A missing file would otherwise spam "Cannot open" warnings in the Image.
    function thumbFor(id) {
        const n = Number(id);
        if (!isFinite(n))
            return "";
        if (thumbReadyId < 0 || n <= thumbReadyId)
            return thumbDir + id + ".png";
        return "";
    }

    Process {
        id: listProc
        property int _runGen: 0
        command: ["cliphist", "list"]
        stdout: StdioCollector {
            id: listCollector
            onStreamFinished: {
                if (listProc._runGen !== root._gen) return;
                const lines = this.text.split("\n");
                const out = [];
                const metaRe = /^\[\[ binary data (.*) \]\]$/;
                const imgRe = /\b(png|jpg|jpeg|gif|bmp|webp)\b/;
                const splitRe = /^(\S+ \S+) (\w+) (\d+)x(\d+)$/;
                for (let i = 0; i < lines.length; i++) {
                    const line = lines[i];
                    const tab = line.indexOf("\t");
                    if (tab < 1)
                        continue;
                    const id = line.substring(0, tab);
                    if (!/^\d+$/.test(id))
                        continue;
                    const preview = line.substring(tab + 1);
                    const m = metaRe.exec(preview);
                    const isImage = m !== null && imgRe.test(m[1]);
                    let label = "";
                    let sizeLabel = "";
                    if (isImage) {
                        const p = splitRe.exec(m[1]);
                        label = p ? p[2] + " " + p[3] + "×" + p[4] : m[1];
                        sizeLabel = p ? p[1] : "";
                    }
                    out.push({
                        id: id,
                        preview: preview,
                        text: isImage ? label + " " + sizeLabel : preview,
                        lower: (isImage ? label + " " + sizeLabel : preview).toLowerCase(),
                        isImage: isImage,
                        label: label,
                        sizeLabel: sizeLabel,
                        thumb: isImage ? root.thumbFor(id) : ""
                    });
                }
                root.entries = out;
                root.flushPromotion(out);
                if (root.pending) {
                    root.pending = false;
                    if (root.surfaceOpen)
                        Qt.callLater(root.refresh);
                    else
                        root.dirty = true;
                }
            }
        }
    }
}
