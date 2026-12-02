pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// DEFERRED / KNOWN-BROKEN: the prompt never appears in practice.
// The automatic PolkitAgent registration is intentionally disabled so this shell does not
// intercept system polkit requests and leave them unanswered. Only the manual IPC/FIFO
// askpass path remains, and it is not advertised. See docs/KNOWN-ISSUES.md.
// Do not re-enable the agent without a clean-room test on a machine with no other agent.
Singleton {
    id: root

    signal requested()
    signal finished()

    // Manual/sudo-askpass request mode (when invoked via IPC)
    property bool manualActive: false
    property string manualMessage: ""
    property string manualActionId: ""
    property string manualReplyFile: ""
    property string manualError: ""
    property bool submitting: false

    readonly property bool active: manualActive
    readonly property var flow: null

    readonly property string _allowedFifoDir: {
        const xdg = Quickshell.env("XDG_RUNTIME_DIR");
        const base = (xdg && xdg.length > 0) ? xdg : "/tmp";
        return base + "/dynamic-notch-askpass/";
    }

    function _isValidReplyFifo(path) {
        if (!path || typeof path !== "string") return false;
        if (path.indexOf("..") !== -1) return false;
        if (path.indexOf(_allowedFifoDir) === 0) return true;
        // Fallback for systems without XDG_RUNTIME_DIR (/tmp/dynamic-notch-<uid>/dynamic-notch-askpass/)
        return /^\/tmp\/dynamic-notch-\d+\/dynamic-notch-askpass\/askpass-\d+\.fifo$/.test(path);
    }

    readonly property string message: manualActive ? manualMessage : ""
    readonly property string actionId: manualActive ? manualActionId : ""
    readonly property string promptText: "Password"
    readonly property string errorText: manualError

    // Write askpass reply via stdin so passwords are never exposed in /proc/<pid>/cmdline.
    Process {
        id: replyProc
        property string pendingPayload: ""
        stdinEnabled: true
        onRunningChanged: {
            if (running && pendingPayload !== "") {
                const data = pendingPayload;
                pendingPayload = "";
                write(data);
                stdinEnabled = false;
            }
        }
        onExited: {
            stdinEnabled = true;
        }
    }

    function _sendFifoReply(fifoPath, payload) {
        if (!_isValidReplyFifo(fifoPath)) return;
        replyProc.running = false;
        replyProc.stdinEnabled = true;
        replyProc.pendingPayload = payload;
        replyProc.command = ["sh", "-c", "[ -p \"$1\" ] && cat > \"$1\"", "_", fifoPath];
        replyProc.running = true;
    }

    function openAskpass(msg, actId, replyFile) {
        if (manualActive && manualReplyFile !== "" && manualReplyFile !== replyFile) {
            _sendFifoReply(manualReplyFile, "CANCEL\n");
        }
        if (replyFile && !_isValidReplyFifo(replyFile)) {
            return;
        }
        manualMessage = msg || "Authentication is needed to run command as the super user";
        manualActionId = actId || "sudo.askpass";
        manualReplyFile = replyFile || "";
        manualError = "";
        submitting = false;
        manualActive = true;
        root.requested();
    }

    function submit(password) {
        if (manualActive) {
            const fifo = manualReplyFile;
            manualActive = false;
            manualReplyFile = "";
            submitting = false;
            if (fifo !== "") {
                _sendFifoReply(fifo, "OK:" + password + "\n");
            }
            root.finished();
        }
    }

    function cancel() {
        submitting = false;
        if (manualActive) {
            const fifo = manualReplyFile;
            manualActive = false;
            manualReplyFile = "";
            if (fifo !== "") {
                _sendFifoReply(fifo, "CANCEL\n");
            }
        }
        root.finished();
    }
}
