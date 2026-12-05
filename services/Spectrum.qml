pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// Real-time 4-band audio spectrum powered by cava.
// Runs ONLY when at least one visible AudioWave consumer is active during playback.
Singleton {
    id: root

    property int activeConsumers: 0
    property var levels: [0, 0, 0, 0]
    property bool available: false
    readonly property bool shouldRun: available && activeConsumers > 0 && Media.playing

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
                const parts = data.trim().split(";");
                if (parts.length < 4) return;
                const next = [
                    Math.max(0, Math.min(1, (parseInt(parts[0], 10) || 0) / 100)),
                    Math.max(0, Math.min(1, (parseInt(parts[1], 10) || 0) / 100)),
                    Math.max(0, Math.min(1, (parseInt(parts[2], 10) || 0) / 100)),
                    Math.max(0, Math.min(1, (parseInt(parts[3], 10) || 0) / 100))
                ];
                const cur = root.levels;
                if (cur.length === 4
                    && Math.abs(next[0] - cur[0]) < 0.005
                    && Math.abs(next[1] - cur[1]) < 0.005
                    && Math.abs(next[2] - cur[2]) < 0.005
                    && Math.abs(next[3] - cur[3]) < 0.005) {
                    return;
                }
                root.levels = next;
            }
        }

        onExited: {
            root.levels = [0, 0, 0, 0];
        }
    }
}
