pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Call state tracker & action bridge (Discord/Vencord, external IPC).
// Zero idle CPU: the elapsed duration timer only runs while a call is active.
Singleton {
    id: root

    // "idle" | "ringing" | "active"
    property string state: "idle"
    readonly property bool active: state !== "idle"
    readonly property bool ringing: state === "ringing"
    readonly property bool inCall: state === "active"

    property string callId: ""
    property string app: "Discord"
    property string caller: ""
    property string subtitle: ""
    property string avatar: ""
    property bool muted: false
    property bool deafened: false
    property bool ilaDismissed: false

    property real startedAt: 0
    property int elapsedSec: 0
    readonly property string elapsedText: _formatDuration(elapsedSec)

    readonly property string socketPath: (Quickshell.env("XDG_RUNTIME_DIR") || "/tmp") + "/dynamic-notch-calls.sock"

    signal incomingStarted()
    signal expandRequested()
    signal callEnded()
    signal actionSent(string action, string callId)

    Timer {
        id: callTick
        interval: 1000
        repeat: true
        running: root.state === "active" && root.startedAt > 0
        onTriggered: {
            root.elapsedSec = Math.max(0, Math.floor((Date.now() - root.startedAt) / 1000));
        }
    }

    function _formatDuration(sec) {
        const s = Math.max(0, Math.floor(sec || 0));
        const h = Math.floor(s / 3600);
        const m = Math.floor((s % 3600) / 60);
        const r = s % 60;
        const pad = n => (n < 10 ? "0" + n : String(n));
        if (h > 0) return h + ":" + pad(m) + ":" + pad(r);
        return m + ":" + pad(r);
    }

    function _sendAction(action) {
        const payload = JSON.stringify({
            action: String(action || ""),
            callId: root.callId,
            app: root.app
        }) + "\n";

        root.actionSent(action, root.callId);

        // Deliver to local Unix domain socket if a client bridge (e.g. Vencord native.ts) is listening.
        Quickshell.execDetached([
            "sh", "-c",
            "SOCK=\"$1\"; MSG=\"$2\"; [ -S \"$SOCK\" ] || exit 0; "
            + "if command -v socat >/dev/null 2>&1; then printf '%s' \"$MSG\" | socat -t 1 - UNIX-CONNECT:\"$SOCK\" >/dev/null 2>&1; "
            + "elif command -v python3 >/dev/null 2>&1; then python3 -c 'import socket,sys; s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.settimeout(1); s.connect(sys.argv[1]); s.sendall(sys.argv[2].encode()); s.close()' \"$SOCK\" \"$MSG\" >/dev/null 2>&1; "
            + "elif command -v nc >/dev/null 2>&1; then printf '%s' \"$MSG\" | nc -U -w 1 \"$SOCK\" >/dev/null 2>&1; fi",
            "sh", root.socketPath, payload
        ]);
    }

    function incoming(id, callerName, appName, avatarUrl, subText) {
        const nextId = String(id || "").trim();
        root.callId = nextId || ("call-" + Date.now());
        root.caller = String(callerName || "").trim() || "Unknown";
        root.app = String(appName || "").trim() || "Discord";
        root.avatar = String(avatarUrl || "").trim();
        root.subtitle = String(subText || "").trim();
        root.muted = false;
        root.deafened = false;
        root.startedAt = 0;
        root.elapsedSec = 0;
        root.ilaDismissed = false;
        root.state = "ringing";
        root.incomingStarted();
    }

    function setActive(id, callerName, appName, avatarUrl, subText, isMuted, isDeafened) {
        const nextId = String(id || "").trim();
        const sameCall = (nextId !== "" && nextId === root.callId);
        const wasActive = (root.state === "active" && sameCall);

        if (nextId !== "") root.callId = nextId;
        else if (root.callId === "") root.callId = "call-" + Date.now();

        if (callerName !== undefined && String(callerName).trim() !== "")
            root.caller = String(callerName).trim();
        else if (root.caller === "")
            root.caller = "Voice Call";

        if (appName !== undefined && String(appName).trim() !== "")
            root.app = String(appName).trim();
        if (avatarUrl !== undefined && String(avatarUrl).trim() !== "")
            root.avatar = String(avatarUrl).trim();
        if (subText !== undefined)
            root.subtitle = String(subText).trim();
        if (isMuted !== undefined) root.muted = !!isMuted;
        if (isDeafened !== undefined) root.deafened = !!isDeafened;

        if (!wasActive) {
            root.startedAt = Date.now();
            root.elapsedSec = 0;
            root.ilaDismissed = true;
        }
        root.state = "active";
    }

    function updateState(id, isMuted, isDeafened, callerName, subText) {
        if (root.state === "idle") return;
        const nextId = String(id || "").trim();
        if (nextId !== "" && root.callId !== "" && nextId !== root.callId) return;
        if (isMuted !== undefined) root.muted = !!isMuted;
        if (isDeafened !== undefined) root.deafened = !!isDeafened;
        if (callerName !== undefined && String(callerName).trim() !== "")
            root.caller = String(callerName).trim();
        if (subText !== undefined)
            root.subtitle = String(subText).trim();
    }

    function end(id) {
        const nextId = String(id || "").trim();
        if (nextId !== "" && root.callId !== "" && nextId !== root.callId) return;
        if (root.state === "idle") return;
        root.state = "idle";
        root.callId = "";
        root.caller = "";
        root.subtitle = "";
        root.avatar = "";
        root.muted = false;
        root.deafened = false;
        root.startedAt = 0;
        root.elapsedSec = 0;
        root.ilaDismissed = false;
        root.callEnded();
    }

    function minimizeIla() {
        if (!root.active) return;
        root.ilaDismissed = true;
    }

    function expandIla() {
        if (!root.active) return;
        root.ilaDismissed = false;
        root.expandRequested();
    }

    function accept() {
        if (root.state !== "ringing") return;
        _sendAction("accept");
        // Optimistic transition for instant feedback; collapses ILA into regular LA wing.
        root.startedAt = Date.now();
        root.elapsedSec = 0;
        root.state = "active";
        root.ilaDismissed = true;
    }

    function decline() {
        if (root.state !== "ringing") return;
        _sendAction("decline");
        end(root.callId);
    }

    function hangup() {
        if (!root.active) return;
        _sendAction("hangup");
        end(root.callId);
    }

    function toggleMute() {
        if (!root.active) return;
        root.muted = !root.muted;
        _sendAction("toggleMute");
    }

    function toggleDeafen() {
        if (!root.active) return;
        root.deafened = !root.deafened;
        _sendAction("toggleDeafen");
    }

    function focusApp() {
        if (!root.active) return;
        _sendAction("focus");
        const a = root.app.toLowerCase();
        const pattern = a.indexOf("telegram") !== -1 ? "org\\.telegram\\.desktop|telegram"
                      : a.indexOf("vesktop") !== -1 ? "vesktop"
                      : "discord|vesktop|armcord";
        Quickshell.execDetached(["hyprctl", "dispatch", "focuswindow", "class:^(" + pattern + ")$"]);
    }
}
