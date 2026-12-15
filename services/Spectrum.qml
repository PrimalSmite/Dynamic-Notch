pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// Real-time 4-band audio spectrum powered by cava.
// Runs ONLY when at least one visible AudioWave consumer is active during media playback or an active call.
Singleton {
    id: root

    property int activeConsumers: 0
    property var levels: [0, 0, 0, 0]
    property int callConsumers: 0
    property var callLevels: [0, 0, 0, 0]
    property var _callInLevels: [0, 0, 0, 0]
    property var _callOutLevels: [0, 0, 0, 0]

    property bool available: false
    readonly property bool shouldRun: available && activeConsumers > 0 && Media.playing
    readonly property bool shouldRunCallIn: available && callConsumers > 0 && Calls.inCall && !Calls.deafened
    readonly property bool shouldRunCallOut: available && callConsumers > 0 && Calls.inCall && !Calls.deafened && !Calls.muted && !Audio.micMuted
    readonly property string callInSource: Audio.callPlaybackSerial !== "" ? Audio.callPlaybackSerial : "auto"

    function _parseBands(data) {
        const parts = data.trim().split(";");
        if (parts.length < 4) return null;
        return [
            Math.max(0, Math.min(1, (parseInt(parts[0], 10) || 0) / 100)),
            Math.max(0, Math.min(1, (parseInt(parts[1], 10) || 0) / 100)),
            Math.max(0, Math.min(1, (parseInt(parts[2], 10) || 0) / 100)),
            Math.max(0, Math.min(1, (parseInt(parts[3], 10) || 0) / 100))
        ];
    }

    function _sameLevels(a, b) {
        return a.length === 4 && b.length === 4
            && Math.abs(a[0] - b[0]) < 0.005
            && Math.abs(a[1] - b[1]) < 0.005
            && Math.abs(a[2] - b[2]) < 0.005
            && Math.abs(a[3] - b[3]) < 0.005;
    }

    function _updateCallLevels() {
        const a = root._callInLevels;
        const b = root._callOutLevels;
        const next = [
            Math.max(a[0] || 0, b[0] || 0),
            Math.max(a[1] || 0, b[1] || 0),
            Math.max(a[2] || 0, b[2] || 0),
            Math.max(a[3] || 0, b[3] || 0)
        ];
        if (!_sameLevels(next, root.callLevels)) {
            root.callLevels = next;
        }
    }

    Process {
        running: true
        command: ["sh", "-c", "command -v cava >/dev/null 2>&1 && echo 1 || echo 0"]
        stdout: StdioCollector {
            onStreamFinished: root.available = (text.trim() === "1")
        }
    }

    onShouldRunChanged: {
        if (!shouldRun) {
            levels = [0, 0, 0, 0];
        }
    }

    onShouldRunCallInChanged: {
        if (!shouldRunCallIn) {
            _callInLevels = [0, 0, 0, 0];
            _updateCallLevels();
        }
    }

    onShouldRunCallOutChanged: {
        if (!shouldRunCallOut) {
            _callOutLevels = [0, 0, 0, 0];
            _updateCallLevels();
        }
    }

    onCallInSourceChanged: {
        if (shouldRunCallIn) {
            callInRestartTimer.restart();
        }
    }

    Timer {
        id: callInRestartTimer
        interval: 80
    }

    Process {
        id: cavaProc
        running: root.shouldRun
        command: [
            "sh", "-c",
            "exec cava -p /dev/stdin <<'EOF'\n" +
            "[general]\n" +
            "framerate = 15\n" +
            "bars = 4\n" +
            "sleep_timer = 1\n" +
            "autosens = 1\n" +
            "[input]\n" +
            "method = pipewire\n" +
            "source = auto\n" +
            "[output]\n" +
            "method = raw\n" +
            "raw_target = /dev/stdout\n" +
            "data_format = ascii\n" +
            "ascii_max_range = 100\n" +
            "bar_delimiter = 59\n" +
            "[smoothing]\n" +
            "noise_reduction = 32\n" +
            "EOF"
        ]

        stdout: SplitParser {
            onRead: data => {
                if (!root.shouldRun) return;
                const next = root._parseBands(data);
                if (!next || root._sameLevels(next, root.levels)) return;
                root.levels = next;
            }
        }

        onExited: {
            root.levels = [0, 0, 0, 0];
        }
    }

    // Incoming call audio (Discord/WebRTC playback stream, or default sink fallback)
    Process {
        id: callInProc
        running: root.shouldRunCallIn && !callInRestartTimer.running
        command: [
            "sh", "-c",
            "exec cava -p /dev/stdin <<'EOF'\n" +
            "[general]\n" +
            "framerate = 15\n" +
            "bars = 4\n" +
            "sleep_timer = 1\n" +
            "autosens = 1\n" +
            "lower_cutoff_freq = 80\n" +
            "higher_cutoff_freq = 4000\n" +
            "[input]\n" +
            "method = pipewire\n" +
            "source = " + root.callInSource + "\n" +
            "[output]\n" +
            "method = raw\n" +
            "raw_target = /dev/stdout\n" +
            "data_format = ascii\n" +
            "ascii_max_range = 100\n" +
            "bar_delimiter = 59\n" +
            "[smoothing]\n" +
            "noise_reduction = 32\n" +
            "EOF"
        ]

        stdout: SplitParser {
            onRead: data => {
                if (!root.shouldRunCallIn) return;
                const next = root._parseBands(data);
                if (!next) return;
                root._callInLevels = next;
                root._updateCallLevels();
            }
        }

        onExited: {
            root._callInLevels = [0, 0, 0, 0];
            root._updateCallLevels();
        }
    }

    // Outgoing call audio (default microphone input)
    Process {
        id: callOutProc
        running: root.shouldRunCallOut
        command: [
            "sh", "-c",
            "exec cava -p /dev/stdin <<'EOF'\n" +
            "[general]\n" +
            "framerate = 15\n" +
            "bars = 4\n" +
            "sleep_timer = 1\n" +
            "autosens = 1\n" +
            "lower_cutoff_freq = 80\n" +
            "higher_cutoff_freq = 4000\n" +
            "[input]\n" +
            "method = pulse\n" +
            "source = @DEFAULT_SOURCE@\n" +
            "[output]\n" +
            "method = raw\n" +
            "raw_target = /dev/stdout\n" +
            "data_format = ascii\n" +
            "ascii_max_range = 100\n" +
            "bar_delimiter = 59\n" +
            "[smoothing]\n" +
            "noise_reduction = 32\n" +
            "EOF"
        ]

        stdout: SplitParser {
            onRead: data => {
                if (!root.shouldRunCallOut) return;
                const next = root._parseBands(data);
                if (!next) return;
                root._callOutLevels = next;
                root._updateCallLevels();
            }
        }

        onExited: {
            root._callOutLevels = [0, 0, 0, 0];
            root._updateCallLevels();
        }
    }
}
