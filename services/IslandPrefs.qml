pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// User preferences for Dynamic Notch and Dashboard with persistence.
Singleton {
    id: root

    readonly property string configDir: (Quickshell.env("XDG_CONFIG_HOME") || (Quickshell.env("HOME") + "/.config")) + "/dynamic-notch"
    readonly property string configPath: configDir + "/preferences.json"

    property bool showSeconds: false
    property string compactWidget: "weather" // "weather" | "cpu" | "net" | "none"
    property bool showVolumeOsd: true
    property bool showLayoutOsd: true
    property bool autoCollapse: true
    property bool hideInGames: true
    property bool showOsdInGames: false

    // ── Appearance Preferences ──
    property real uiScale: 1.15
    property int fontSize: 13
    property string fontFamily: "SF Pro Display"
    property string accentColor: "#FFFFFF"

    // ── Live Activity Wings Preferences ──
    property bool liveWingsEnabled: true
    property string liveActivityStyle: "inline" // "inline" | "duo"
    property bool liveMediaEnabled: true
    property bool liveMediaShowTitle: false
    property bool liveRecorder: true
    property bool liveClipboardPulse: true
    property bool liveClipboardPreview: false
    property bool liveMicPrivacy: true
    property bool liveThermalAlert: true
    property bool liveSystemModes: true
    property bool liveAudioMuted: true
    property bool liveCapsLock: true
    property bool liveTrackOsd: true
    property bool liveModeOsd: true
    property bool liveGamepadOsd: true
    property bool liveUsbOsd: true
    property bool liveCpuProfileOsd: true
    property bool liveAmbientGlow: true
    property bool ambientGlowFull: true
    property int recCountdown: 3   // 0 | 3 | 5 | 10 seconds before recording starts

    property bool _dirty: false

    readonly property var _validCompactWidgets: ["weather", "cpu", "net", "none"]
    readonly property var _toggleableBoolKeys: [
        "showSeconds", "showVolumeOsd", "showLayoutOsd", "autoCollapse",
        "hideInGames", "showOsdInGames", "liveWingsEnabled", "liveMediaEnabled",
        "liveMediaShowTitle", "liveRecorder", "liveClipboardPulse", "liveClipboardPreview", "liveMicPrivacy",
        "liveThermalAlert", "liveSystemModes", "liveAudioMuted", "liveCapsLock",
        "liveTrackOsd", "liveModeOsd", "liveGamepadOsd", "liveUsbOsd", "liveCpuProfileOsd", "liveAmbientGlow", "ambientGlowFull"
    ]

    Process {
        id: initDirProc
        running: true
        command: ["sh", "-c", "mkdir -p \"$1\" && if [ ! -f \"$2\" ]; then printf '%s' \"$3\" > \"$2\"; fi", "sh", root.configDir, root.configPath, "{}"]
        onExited: {
            if (configFile.path !== root.configPath) {
                configFile.path = root.configPath;
            } else {
                configFile.reload();
            }
        }
    }

    FileView {
        id: configFile
        path: ""
        onLoaded: {
            if (root._dirty) return;
            try {
                const txt = configFile.text();
                if (!txt || !txt.trim()) return;
                const data = JSON.parse(txt);
                if (data.showSeconds !== undefined) root.showSeconds = !!data.showSeconds;
                if (data.compactWidget !== undefined && root._validCompactWidgets.indexOf(String(data.compactWidget)) !== -1)
                    root.compactWidget = String(data.compactWidget);
                if (data.showVolumeOsd !== undefined) root.showVolumeOsd = !!data.showVolumeOsd;
                if (data.showLayoutOsd !== undefined) root.showLayoutOsd = !!data.showLayoutOsd;
                if (data.autoCollapse !== undefined) root.autoCollapse = !!data.autoCollapse;
                if (data.hideInGames !== undefined) root.hideInGames = !!data.hideInGames;
                if (data.showOsdInGames !== undefined) root.showOsdInGames = !!data.showOsdInGames;
                if (data.uiScale !== undefined && typeof data.uiScale === "number" && isFinite(data.uiScale))
                    root.uiScale = Math.max(0.75, Math.min(2.0, data.uiScale));
                if (data.fontSize !== undefined && typeof data.fontSize === "number" && isFinite(data.fontSize))
                    root.fontSize = Math.max(9, Math.min(20, Math.round(data.fontSize)));
                if (data.fontFamily !== undefined && typeof data.fontFamily === "string" && data.fontFamily.length > 0)
                    root.fontFamily = data.fontFamily;
                if (data.accentColor !== undefined && typeof data.accentColor === "string" && /^#[0-9A-Fa-f]{6}$/.test(data.accentColor))
                    root.accentColor = data.accentColor;
                if (data.liveWingsEnabled !== undefined) root.liveWingsEnabled = !!data.liveWingsEnabled;
                if (data.liveActivityStyle === "duo" || data.liveActivityStyle === "inline") root.liveActivityStyle = "inline";
                if (data.liveMediaEnabled !== undefined) root.liveMediaEnabled = !!data.liveMediaEnabled;
                if (data.liveMediaShowTitle !== undefined) root.liveMediaShowTitle = !!data.liveMediaShowTitle;
                if (data.liveRecorder !== undefined) root.liveRecorder = !!data.liveRecorder;
                if (data.liveClipboardPulse !== undefined) root.liveClipboardPulse = !!data.liveClipboardPulse;
                if (data.liveClipboardPreview !== undefined) root.liveClipboardPreview = !!data.liveClipboardPreview;
                if (data.liveMicPrivacy !== undefined) root.liveMicPrivacy = !!data.liveMicPrivacy;
                if (data.liveThermalAlert !== undefined) root.liveThermalAlert = !!data.liveThermalAlert;
                if (data.liveSystemModes !== undefined) root.liveSystemModes = !!data.liveSystemModes;
                if (data.liveAudioMuted !== undefined) root.liveAudioMuted = !!data.liveAudioMuted;
                if (data.liveCapsLock !== undefined) root.liveCapsLock = !!data.liveCapsLock;
                if (data.liveTrackOsd !== undefined) root.liveTrackOsd = !!data.liveTrackOsd;
                if (data.liveModeOsd !== undefined) root.liveModeOsd = !!data.liveModeOsd;
                if (data.liveGamepadOsd !== undefined) root.liveGamepadOsd = !!data.liveGamepadOsd;
                if (data.liveUsbOsd !== undefined) root.liveUsbOsd = !!data.liveUsbOsd;
                if (data.liveCpuProfileOsd !== undefined) root.liveCpuProfileOsd = !!data.liveCpuProfileOsd;
                if (data.liveAmbientGlow !== undefined) root.liveAmbientGlow = !!data.liveAmbientGlow;
                if (data.ambientGlowFull !== undefined) root.ambientGlowFull = !!data.ambientGlowFull;
                if (typeof data.recCountdown === "number" && [0, 3, 5, 10].indexOf(data.recCountdown) !== -1)
                    root.recCountdown = data.recCountdown;
            } catch (e) {
                console.log("[IslandPrefs] Config load exception:", e);
            }
        }
    }

    Timer {
        id: saveTimer
        interval: 250
        repeat: false
        onTriggered: root._writeDisk()
    }

    function save() {
        root._dirty = true;
        saveTimer.restart();
    }

    function _writeDisk() {
        const data = {
            showSeconds: root.showSeconds,
            compactWidget: root.compactWidget,
            showVolumeOsd: root.showVolumeOsd,
            showLayoutOsd: root.showLayoutOsd,
            autoCollapse: root.autoCollapse,
            hideInGames: root.hideInGames,
            showOsdInGames: root.showOsdInGames,
            uiScale: root.uiScale,
            fontSize: root.fontSize,
            fontFamily: root.fontFamily,
            accentColor: root.accentColor,
            liveWingsEnabled: root.liveWingsEnabled,
            liveActivityStyle: root.liveActivityStyle,
            liveMediaEnabled: root.liveMediaEnabled,
            liveMediaShowTitle: root.liveMediaShowTitle,
            liveRecorder: root.liveRecorder,
            liveClipboardPulse: root.liveClipboardPulse,
            liveClipboardPreview: root.liveClipboardPreview,
            liveMicPrivacy: root.liveMicPrivacy,
            liveThermalAlert: root.liveThermalAlert,
            liveSystemModes: root.liveSystemModes,
            liveAudioMuted: root.liveAudioMuted,
            liveCapsLock: root.liveCapsLock,
            liveTrackOsd: root.liveTrackOsd,
            liveModeOsd: root.liveModeOsd,
            liveGamepadOsd: root.liveGamepadOsd,
            liveUsbOsd: root.liveUsbOsd,
            liveCpuProfileOsd: root.liveCpuProfileOsd,
            liveAmbientGlow: root.liveAmbientGlow,
            ambientGlowFull: root.ambientGlowFull,
            recCountdown: root.recCountdown
        };
        const json = JSON.stringify(data, null, 2);
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$3.tmp.$$\" && printf '%s' \"$2\" > \"$tmp\" && mv -f \"$tmp\" \"$3\"",
            "sh", root.configDir, json, root.configPath
        ]);
    }

    function setRecCountdown(sec) {
        if ([0, 3, 5, 10].indexOf(sec) === -1) return;
        root.recCountdown = sec;
        save();
    }

    function cycleRecCountdown() {
        const opts = [0, 3, 5, 10];
        setRecCountdown(opts[(opts.indexOf(root.recCountdown) + 1) % opts.length]);
    }

    function setLiveActivityStyle(style) {
        // Duo Bubble is deferred; keep inline mode active
        root.liveActivityStyle = "inline";
        save();
    }

    function setScale(s) {
        if (typeof s !== "number" || !isFinite(s)) return;
        root.uiScale = Math.max(0.75, Math.min(2.0, Math.round(s * 100) / 100));
        save();
    }

    function setFontSize(fs) {
        if (typeof fs !== "number" || !isFinite(fs)) return;
        root.fontSize = Math.max(9, Math.min(20, Math.round(fs)));
        save();
    }

    function setFontFamily(ff) {
        if (typeof ff !== "string") return;
        const clean = ff.replace(/[\r\n"]/g, "").trim();
        if (!clean) return;
        root.fontFamily = clean;
        save();
    }

    function setRimGlowMode(mode) {
        if (mode === "off") {
            root.liveAmbientGlow = false;
            root.ambientGlowFull = false;
        } else if (mode === "bottom" || mode === "partial") {
            root.liveAmbientGlow = true;
            root.ambientGlowFull = false;
        } else if (mode === "full") {
            root.liveAmbientGlow = true;
            root.ambientGlowFull = true;
        } else {
            return;
        }
        save();
    }

    function setCompactWidget(w) {
        if (_validCompactWidgets.indexOf(w) === -1) return;
        root.compactWidget = w;
        save();
    }

    function toggleSeconds() {
        root.showSeconds = !root.showSeconds;
        save();
    }

    function toggleVolumeOsd() {
        root.showVolumeOsd = !root.showVolumeOsd;
        save();
    }

    function toggleLayoutOsd() {
        root.showLayoutOsd = !root.showLayoutOsd;
        save();
    }

    function toggleAutoCollapse() {
        root.autoCollapse = !root.autoCollapse;
        save();
    }

    function toggleHideInGames() {
        root.hideInGames = !root.hideInGames;
        save();
    }

    function toggleShowOsdInGames() {
        root.showOsdInGames = !root.showOsdInGames;
        save();
    }

    function togglePref(key) {
        if (_toggleableBoolKeys.indexOf(key) === -1) return;
        root[key] = !root[key];
        save();
    }

    function setAccentColor(hex) {
        if (typeof hex !== "string" || !/^#[0-9A-Fa-f]{6}$/.test(hex)) return;
        root.accentColor = hex.toUpperCase();
        save();
    }

    function resetDefaults() {
        root.showSeconds = false;
        root.compactWidget = "weather";
        root.showVolumeOsd = true;
        root.showLayoutOsd = true;
        root.autoCollapse = true;
        root.hideInGames = true;
        root.showOsdInGames = false;
        root.uiScale = 1.15;
        root.fontSize = 13;
        root.fontFamily = "SF Pro Display";
        root.accentColor = "#FFFFFF";
        root.liveWingsEnabled = true;
        root.liveActivityStyle = "inline";
        root.liveMediaEnabled = true;
        root.liveMediaShowTitle = false;
        root.liveRecorder = true;
        root.liveClipboardPulse = true;
        root.liveClipboardPreview = false;
        root.liveMicPrivacy = true;
        root.liveThermalAlert = true;
        root.liveSystemModes = true;
        root.liveAudioMuted = true;
        root.liveCapsLock = true;
        root.liveTrackOsd = true;
        root.liveModeOsd = true;
        root.liveGamepadOsd = true;
        root.liveUsbOsd = true;
        root.liveCpuProfileOsd = true;
        root.liveAmbientGlow = true;
        root.ambientGlowFull = true;
        root.recCountdown = 3;
        save();
    }
}
