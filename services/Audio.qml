pragma Singleton
import Quickshell
import Quickshell.Services.Pipewire
import QtQuick

// Default output volume and microphone input state (PipeWire).
Singleton {
    id: root

    readonly property PwNode sink: Pipewire.defaultAudioSink
    readonly property bool ready: sink !== null && sink.ready && sink.audio !== null
    readonly property real volume: ready ? sink.audio.volume : 0
    readonly property bool muted: ready ? sink.audio.muted : false

    readonly property PwNode _rawSource: Pipewire.defaultAudioSource
    readonly property PwNode source: {
        const s = root._rawSource;
        if (!s) return null;
        const sClass = s.properties ? String(s.properties["media.class"] || "") : "";
        if (sClass === "Audio/Sink" && s.name && Pipewire.nodes) {
            const nodes = Pipewire.nodes.values;
            for (let i = 0; i < nodes.length; i++) {
                const n = nodes[i];
                if (!n || n.isStream || n.name !== s.name) continue;
                const nc = n.properties ? String(n.properties["media.class"] || "") : "";
                if (nc.indexOf("Audio/Duplex") !== -1 || nc.indexOf("Audio/Source") !== -1) {
                    return n;
                }
            }
        }
        return s;
    }
    readonly property bool sourceReady: source !== null && source.ready && source.audio !== null
    readonly property bool micMuted: sourceReady ? source.audio.muted : false

    readonly property var _inputStreams: {
        const nodes = Pipewire.nodes ? Pipewire.nodes.values : [];
        const out = [];
        for (let i = 0; i < nodes.length; i++) {
            const n = nodes[i];
            if (n && n.isStream && !n.isSink) out.push(n);
        }
        return out;
    }

    // Detect active capture streams listening to an audio input (e.g. Discord, OBS, browser call),
    // excluding desktop/sink monitor capture streams such as cava or screen recorder output capture.
    readonly property bool micInUse: {
        const streams = root._inputStreams;
        for (let i = 0; i < streams.length; i++) {
            const n = streams[i];
            if (!n || !n.ready || !n.audio) continue;
            const props = n.properties || ({});
            const mclass = String(props["media.class"] || "");
            if (mclass.indexOf("Stream/Input/Audio") === -1) continue;
            if (String(props["stream.capture.sink"] || "").toLowerCase() === "true") continue;
            const app = String(props["application.name"] || props["node.name"] || n.name || "").toLowerCase();
            if (app === "cava" || app.indexOf("cava") !== -1) continue;
            return true;
        }
        return false;
    }

    // Active voice-call playback stream PipeWire object.serial (e.g. Discord/Vesktop WEBRTC VoiceEngine playStream).
    // Empty string when not in a call or when no matching playback stream is found.
    readonly property string callPlaybackSerial: {
        if (!Calls.inCall || !Pipewire.nodes) return "";
        const nodes = Pipewire.nodes.values;
        const appHint = String(Calls.app || "").toLowerCase();
        let fallbackSerial = "";
        for (let i = 0; i < nodes.length; i++) {
            const n = nodes[i];
            if (!n || !n.ready || !n.isStream || !n.isSink) continue;
            const props = n.properties || ({});
            const mclass = String(props["media.class"] || "");
            if (mclass !== "" && mclass.indexOf("Stream/Output/Audio") === -1) continue;
            const app = String(props["application.name"] || "").toLowerCase();
            const nodeName = String(props["node.name"] || n.name || "").toLowerCase();
            const mediaName = String(props["media.name"] || "").toLowerCase();
            const bin = String(props["application.process.binary"] || "").toLowerCase();
            const serial = String(props["object.serial"] || n.id || "").trim();
            if (!/^[A-Za-z0-9._:@-]+$/.test(serial)) continue;

            if ((app.indexOf("webrtc") !== -1 || nodeName.indexOf("webrtc") !== -1)
                && (mediaName.indexOf("play") !== -1 || mediaName === "")) {
                return serial;
            }
            if (appHint !== "" && (app.indexOf(appHint) !== -1 || nodeName.indexOf(appHint) !== -1 || bin.indexOf(appHint) !== -1)) {
                if (fallbackSerial === "") fallbackSerial = serial;
            } else if (app.indexOf("discord") !== -1 || app.indexOf("vesktop") !== -1 || app.indexOf("armcord") !== -1
                       || bin.indexOf("discord") !== -1 || bin.indexOf("vesktop") !== -1) {
                if (fallbackSerial === "") fallbackSerial = serial;
            }
        }
        return fallbackSerial;
    }

    readonly property string icon: muted || volume <= 0.001 ? "volume_off"
                                 : volume < 0.34 ? "volume_mute"
                                 : volume < 0.67 ? "volume_down" : "volume_up"

    readonly property var _inputDevices: {
        const nodes = Pipewire.nodes ? Pipewire.nodes.values : [];
        const out = [];
        for (let i = 0; i < nodes.length; i++) {
            const n = nodes[i];
            if (!n || n.isStream || !n.audio) continue;
            const props = n.properties || ({});
            const mclass = String(props["media.class"] || "");
            if (mclass.indexOf("Audio/Source") !== -1 || mclass.indexOf("Audio/Duplex") !== -1 || (!n.isSink && mclass === "")) {
                out.push(n);
            }
        }
        return out;
    }

    PwObjectTracker {
        objects: Pipewire.nodes ? Pipewire.nodes.values : []
    }

    function cleanSinkName(node) {
        if (!node) return "";
        let raw = (node.description || node.nickname || node.name || "").trim();
        raw = raw.replace(/\s+(Analog|Digital)\s+Stereo.*$/i, "")
                 .replace(/\s+IEC958.*$/i, "")
                 .replace(/\s*\([^)]*Controller[^)]*\)/gi, "")
                 .trim();
        return raw || "Audio Output";
    }

    function iconForNode(node) {
        const s = cleanSinkName(node).toLowerCase();
        if (s.indexOf("headphone") !== -1 || s.indexOf("headset") !== -1 || s.indexOf("earbud") !== -1 || s.indexOf("buds") !== -1)
            return "headphones";
        if (s.indexOf("hdmi") !== -1 || s.indexOf("displayport") !== -1 || s.indexOf("monitor") !== -1 || s.indexOf("tv") !== -1)
            return "tv";
        if (s.indexOf("usb") !== -1) return "usb";
        return "speaker";
    }

    function isDefaultSink(node) {
        if (!node || !sink) return false;
        return node === sink || node.id === sink.id || (node.name && node.name === sink.name);
    }

    readonly property string sinkName: cleanSinkName(sink)

    readonly property string sinkIcon: iconForNode(sink)

    signal volumeStepped(real delta, int boundary)
    signal micMuteToggled(bool muted)
    signal sinkSwitched(string name, string icon)

    property bool _audioInitDone: false
    property int _lastSinkId: -1
    property bool _lastMicMuted: false

    Timer {
        interval: 1200
        running: true
        repeat: false
        onTriggered: {
            root._lastSinkId = root.sink ? root.sink.id : -1;
            root._lastMicMuted = root.micMuted;
            root._audioInitDone = true;
        }
    }

    onSinkChanged: {
        if (!_audioInitDone || !sink) return;
        if (sink.id !== _lastSinkId) {
            _lastSinkId = sink.id;
            sinkSwitched(sinkName, sinkIcon);
        }
    }

    onMicMutedChanged: {
        if (!_audioInitDone) return;
        if (micMuted !== _lastMicMuted) {
            _lastMicMuted = micMuted;
            micMuteToggled(micMuted);
        }
    }

    function setVolume(v) {
        if (!ready || !isFinite(v)) return;
        sink.audio.muted = false;
        sink.audio.volume = Math.max(0, Math.min(1, v));
    }
    function setSink(node) {
        if (node) Pipewire.preferredDefaultAudioSink = node;
    }
    function setSource(node) {
        if (node) Pipewire.preferredDefaultAudioSource = node;
    }
    function step(d) {
        if (!ready || !isFinite(d)) return;
        const cur = sink.audio.muted ? 0 : sink.audio.volume;
        const next = cur + d;
        const boundary = (d > 0 && cur >= 0.995) ? 1 : (d < 0 && cur <= 0.005) ? -1 : 0;
        setVolume(next);
        volumeStepped(d, boundary);
    }
    function toggleMute() { if (ready) sink.audio.muted = !sink.audio.muted; }
    function toggleMic() {
        const targetMuted = !root.micMuted;
        let touched = false;
        const devs = root._inputDevices;
        for (let i = 0; i < devs.length; i++) {
            const n = devs[i];
            if (!n || !n.ready || !n.audio) continue;
            const props = n.properties || ({});
            const mclass = String(props["media.class"] || "");
            if (mclass !== "" && mclass.indexOf("Audio/Source") === -1 && mclass.indexOf("Audio/Duplex") === -1) continue;
            n.audio.muted = targetMuted;
            touched = true;
        }
        if (sourceReady) {
            source.audio.muted = targetMuted;
            touched = true;
        }
        // Also mute any sibling nodes sharing source.name (e.g. audiorelay-virtual-mic-sink Audio/Sink + Audio/Duplex + input.* loopback)
        const sName = source ? source.name : "";
        if (sName && Pipewire.nodes) {
            const all = Pipewire.nodes.values;
            for (let i = 0; i < all.length; i++) {
                const n = all[i];
                if (!n || !n.ready || !n.audio) continue;
                if (n.name === sName || n.name === ("input." + sName)) {
                    n.audio.muted = targetMuted;
                    touched = true;
                }
            }
        }
        const muteArg = targetMuted ? "1" : "0";
        Quickshell.execDetached([
            "sh", "-c",
            "if command -v pactl >/dev/null 2>&1; then " +
            "  for id in $(pactl list sources short 2>/dev/null | awk '$2 !~ /\\.monitor$/ {print $1}'); do " +
            "    pactl set-source-mute \"$id\" " + muteArg + " 2>/dev/null; " +
            "  done; " +
            "elif command -v wpctl >/dev/null 2>&1; then " +
            "  wpctl set-mute @DEFAULT_AUDIO_SOURCE@ " + muteArg + "; " +
            "fi"
        ]);
    }

    function cycleSink() {
        const nodes = Pipewire.nodes ? Pipewire.nodes.values : [];
        const sinks = [];
        for (let i = 0; i < nodes.length; i++) {
            const n = nodes[i];
            if (n && n.isSink && !n.isStream && n.audio) sinks.push(n);
        }
        if (sinks.length <= 1) return;
        let idx = -1;
        for (let i = 0; i < sinks.length; i++) {
            if (root.sink && (sinks[i].id === root.sink.id || sinks[i].name === root.sink.name)) {
                idx = i;
                break;
            }
        }
        const next = sinks[(idx + 1) % sinks.length];
        if (next) setSink(next);
    }
}
