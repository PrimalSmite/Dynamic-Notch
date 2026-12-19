pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// IPC for Hyprland keybindings:
//   qs -p <path> ipc call island toggle
//   qs -p <path> ipc call island open launcher     (launcher, notifications, mixer, sysmon, recorder, timer, wallpaper, clipboard, notes, settings, power, calendar, weather, media)
//   qs -p <path> ipc call island close
//   qs -p <path> ipc call island nextPanel / prevPanel
//   qs -p <path> ipc call island volUp / volDown / mute
//   qs -p <path> ipc call island playPause / nextTrack / prevTrack
//   qs -p <path> ipc call island dnd / record
Singleton {
    id: root
    signal toggleRequested()
    signal closeRequested()
    signal openRequested(string panel)
    signal cycleRequested(int delta)

    readonly property var validPanels: [
        "launcher", "notifications", "mixer", "sysmon", "recorder",
        "timer", "wallpaper", "clipboard", "notes", "settings", "power",
        "calendar", "weather", "media"
    ]
    readonly property var validSettingsCategories: [
        "island", "monitors", "look", "animations", "input",
        "binds", "misc", "apps", "sysinfo", "about"
    ]

    IpcHandler {
        target: "island"
        function toggle() { root.toggleRequested(); }
        function close() { root.closeRequested(); }
        function open(panel: string) {
            const p = String(panel || "").trim();
            if (root.validPanels.indexOf(p) === -1) return;
            root.openRequested(p);
        }
        function media() { root.openRequested("media"); }
        function mixer() { root.openRequested("mixer"); }
        function nextPanel() { root.cycleRequested(1); }
        function prevPanel() { root.cycleRequested(-1); }
        function volUp() {
            const s = Math.max(0.01, Math.min(0.25, (HyprConf.volumeStep || 5) / 100));
            Audio.step(s);
        }
        function volDown() {
            const s = Math.max(0.01, Math.min(0.25, (HyprConf.volumeStep || 5) / 100));
            Audio.step(-s);
        }
        function mute() { Audio.toggleMute(); }
        function playPause() { Media.togglePlay(); }
        function nextTrack() { Media.next(); }
        function prevTrack() { Media.prev(); }
        function dnd() { Notifs.dnd = !Notifs.dnd; }
        function record() {
            if (Recorder.recording || Recorder.selectingRegion || Recorder.counting) Recorder.stop();
            else Recorder.start("screen");
        }
        function refreshWeather() { Weather.refresh(); }
        // DEFERRED: askpass is non-functional and disabled; see docs/KNOWN-ISSUES.md.
        function askpass(msg: string, actionId: string, replyFile: string) {
            console.warn("IslandIpc: askpass is deferred and disabled.");
        }
        function liveStart(id: string, label: string, icon: string, progress: real) {
            LiveActivity.startTask(id, label, icon, progress);
        }
        function liveProgress(id: string, progress: real, label: string) {
            LiveActivity.updateTask(id, progress, label);
        }
        function liveDone(id: string, ok: bool) {
            LiveActivity.finishTask(id, ok);
        }
        function liveClear(id: string) {
            LiveActivity.clearTask(id);
        }
        function toggleMic() { Audio.toggleMic(); }
        function cycleSink() { Audio.cycleSink(); }
        function toggleKeepAwake() { SysToggles.toggleKeepAwake(); }
        function toggleNightLight() { SysToggles.toggleNightLight(); }
        function screenshotRegion() { SysToggles.takeScreenshotRegion(); }
        function screenshotFull() { SysToggles.takeScreenshotFull(); }
        function screenshotTaken(mode: string) {
            Clipboard.suppressCopied(1500);
            SysToggles.screenshotTaken(mode || "region");
        }
        function settingsApp() { HyprConf.toggleWindow("island"); }
        function openSettingsCategory(cat: string) {
            const c = String(cat || "island").trim();
            if (root.validSettingsCategories.indexOf(c) === -1) return;
            HyprConf.openWindow(c);
        }
        function cycleCpuProfile() { CpuProfile.cycleProfile(1); }
        function setCpuProfile(profile: string) { CpuProfile.setProfile(profile); }
        function lock() {
            Quickshell.execDetached(["sh", "-c", "pgrep -x hyprlock >/dev/null 2>&1 || hyprlock >/dev/null 2>&1 || loginctl lock-session >/dev/null 2>&1"]);
        }
        function isLocked(): bool { return Lock.locked; }
        function callIncoming(id: string, caller: string, app: string, avatar: string, subtitle: string) {
            Calls.incoming(id, caller, app, avatar, subtitle);
        }
        function callActive(id: string, caller: string, app: string, avatar: string, subtitle: string) {
            Calls.setActive(id, caller, app, avatar, subtitle);
        }
        function callUpdate(id: string, muted: bool, deafened: bool) {
            Calls.updateState(id, muted, deafened);
        }
        function callEnd(id: string) {
            Calls.end(id);
        }
        function callExpand() {
            Calls.expandIla();
        }
        function callMinimize() {
            Calls.minimizeIla();
        }
    }
}
