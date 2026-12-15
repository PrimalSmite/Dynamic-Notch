pragma Singleton
import Quickshell
import Quickshell.Io
import Quickshell.Services.Pam
import QtQuick

// Shared session lock state, PAM authentication, avatar/network detection, and lyrics lookup.
Singleton {
    id: root

    property bool locked: false
    property bool unlocking: false
    property bool startupLock: false
    readonly property int unlockDurationMs: 360
    property string password: ""
    property bool authenticating: false
    property string errorMessage: ""
    property bool mediaExpanded: false
    property bool lyricsOpen: false
    property string lyricsText: ""
    property bool lyricsLoading: false
    property string _lyricsKey: ""

    readonly property string username: Quickshell.env("USER") || "user"
    readonly property string userInitial: username.length > 0 ? username.charAt(0).toUpperCase() : "U"
    property string avatarUrl: ""
    property string fallbackWallpaper: ""
    property string networkIcon: "wifi"

    property string _pendingPassword: ""
    property bool _consumerRegistered: false

    readonly property string wallpaperUrl: {
        if (Wallpapers.currentWall !== "")
            return Wallpapers.fileUrl(Wallpapers.currentWall);
        if (fallbackWallpaper !== "")
            return Paths.fileUrl(fallbackWallpaper);
        if (Wallpapers.allWalls.length > 0)
            return Wallpapers.fileUrl(Wallpapers.allWalls[0]);
        return "";
    }

    signal authFailed()
    signal focusRequested()

    function _setMediaConsumer(active) {
        if (active && !_consumerRegistered) {
            _consumerRegistered = true;
            Media.activeConsumers++;
        } else if (!active && _consumerRegistered) {
            _consumerRegistered = false;
            Media.activeConsumers = Math.max(0, Media.activeConsumers - 1);
        }
    }

    Timer {
        id: unlockFinishTimer
        interval: root.unlockDurationMs
        repeat: false
        onTriggered: root.finishUnlock()
    }

    function _syncSentinel(active) {
        const dir = Quickshell.env("XDG_RUNTIME_DIR") || "/tmp";
        const path = dir + "/dynamic-notch-lock-active";
        sentinelProc.running = false;
        sentinelProc.command = active ? ["touch", path] : ["rm", "-f", path];
        sentinelProc.running = true;
    }

    function lock(isStartup) {
        unlockFinishTimer.stop();
        if (locked && !unlocking) {
            focusRequested();
            return;
        }
        unlocking = false;
        startupLock = Boolean(isStartup);
        password = "";
        _pendingPassword = "";
        errorMessage = "";
        authenticating = false;
        mediaExpanded = false;
        lyricsOpen = false;
        _setMediaConsumer(true);
        _syncSentinel(true);
        Media.sync();
        Keyboard.pollCaps();
        netCheckProc.running = false;
        netCheckProc.running = true;
        locked = true;
    }

    function beginUnlock() {
        if (!locked || unlocking) return;
        if (pam.active) pam.abort();
        password = "";
        _pendingPassword = "";
        errorMessage = "";
        authenticating = false;
        unlocking = true;
        unlockFinishTimer.restart();
    }

    function finishUnlock() {
        unlockFinishTimer.stop();
        if (pam.active) pam.abort();
        password = "";
        _pendingPassword = "";
        errorMessage = "";
        authenticating = false;
        unlocking = false;
        startupLock = false;
        mediaExpanded = false;
        lyricsOpen = false;
        _setMediaConsumer(false);
        _syncSentinel(false);
        locked = false;
    }

    function unlock() {
        finishUnlock();
    }

    function submit() {
        if (!locked || unlocking || authenticating) return;
        if (password.length === 0) {
            errorMessage = "Enter your password to unlock";
            authFailed();
            return;
        }
        authenticating = true;
        errorMessage = "";
        _pendingPassword = password;
        if (pam.active) pam.abort();
        if (!pam.start()) {
            authenticating = false;
            _pendingPassword = "";
            errorMessage = "Authentication failed to start";
            authFailed();
        }
    }

    function toggleMediaExpanded() {
        if (!Media.player || Media.trackTitle === "") return;
        mediaExpanded = !mediaExpanded;
        if (!mediaExpanded) lyricsOpen = false;
    }

    function toggleLyrics() {
        if (!Media.player || Media.trackTitle === "") return;
        lyricsOpen = !lyricsOpen;
        if (lyricsOpen) {
            if (!mediaExpanded) mediaExpanded = true;
            fetchLyrics();
        }
    }

    function fetchLyrics() {
        const title = (Media.trackTitle || "").trim();
        const artist = (Media.trackArtist || "").trim();
        if (!title) {
            lyricsText = "";
            lyricsLoading = false;
            return;
        }
        const key = title + "|" + artist;
        if (key === _lyricsKey && lyricsText !== "") return;
        _lyricsKey = key;
        lyricsLoading = true;
        lyricsText = "";
        lyricsProc.running = false;
        lyricsProc.command = [
            "python3", "-c",
            "import sys, json, re, urllib.request, urllib.parse\n" +
            "title, artist = sys.argv[1], sys.argv[2]\n" +
            "params = {'track_name': title}\n" +
            "if artist: params['artist_name'] = artist\n" +
            "url = 'https://lrclib.net/api/get?' + urllib.parse.urlencode(params)\n" +
            "try:\n" +
            "    req = urllib.request.Request(url, headers={'User-Agent': 'DynamicNotch-LockScreen/1.0'})\n" +
            "    with urllib.request.urlopen(req, timeout=5) as r:\n" +
            "        data = json.loads(r.read().decode('utf-8'))\n" +
            "    txt = data.get('plainLyrics') or ''\n" +
            "    if not txt and data.get('syncedLyrics'):\n" +
            "        txt = re.sub(r'^\\[\\d+:\\d+(?:\\.\\d+)?\\]\\s*', '', data['syncedLyrics'], flags=re.M)\n" +
            "    print(txt.strip())\n" +
            "except Exception:\n" +
            "    pass\n",
            title, artist
        ];
        lyricsProc.running = true;
    }

    function timeAgo(d) {
        if (!d) return "";
        const sec = Math.max(0, Math.floor((Date.now() - d.getTime()) / 1000));
        if (sec < 60) return "now";
        const min = Math.floor(sec / 60);
        if (min < 60) return min + "m ago";
        const hr = Math.floor(min / 60);
        if (hr < 24) return hr + "h ago";
        return Math.floor(hr / 24) + "d ago";
    }

    PamContext {
        id: pam
        configDirectory: "/etc/pam.d"
        config: "login"
        user: root.username

        onPamMessage: {
            if (pam.responseRequired) {
                const pw = root._pendingPassword;
                root._pendingPassword = "";
                pam.respond(pw);
            }
        }

        onCompleted: result => {
            if (result === PamResult.Success) {
                root.beginUnlock();
            } else {
                root.authenticating = false;
                root._pendingPassword = "";
                root.password = "";
                if (result === PamResult.MaxTries)
                    root.errorMessage = "Too many attempts";
                else
                    root.errorMessage = "Incorrect password";
                root.authFailed();
            }
        }

        onError: err => {
            root.authenticating = false;
            root._pendingPassword = "";
            root.password = "";
            root.errorMessage = "Authentication error";
            root.authFailed();
        }
    }

    Connections {
        target: Media
        function onTrackTitleChanged() {
            if (root.locked && root.lyricsOpen)
                root.fetchLyrics();
        }
        function onPlayerChanged() {
            if (!Media.player) {
                root.mediaExpanded = false;
                root.lyricsOpen = false;
            }
        }
    }

    // One-shot startup probe for user avatar and fallback wallpaper
    Process {
        id: initProbe
        running: true
        command: [
            "sh", "-c",
            "for f in \"$HOME/.face\" \"$HOME/.face.icon\" \"/var/lib/AccountsService/icons/$USER\"; do " +
            "  if [ -r \"$f\" ] && [ -s \"$f\" ]; then printf 'AVATAR:%s\\n' \"$f\"; break; fi; " +
            "done; " +
            "for w in \"$HOME/.cache/dynamic-notch/wallpaper\" \"$HOME/.cache/dynamic-notch-wallpaper\"; do " +
            "  if [ -r \"$w\" ]; then P=$(cat \"$w\"); [ -r \"$P\" ] && printf 'WALL:%s\\n' \"$P\" && break; fi; " +
            "done; " +
            "if [ -r \"$HOME/.local/state/caelestia/wallpaper/current\" ]; then " +
            "  printf 'WALL2:%s\\n' \"$(readlink -f \"$HOME/.local/state/caelestia/wallpaper/current\")\"; " +
            "fi; " +
            "SENTINEL=\"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/dynamic-notch-lock-active\"; " +
            "[ -f \"$SENTINEL\" ] && printf 'LOCKED:1\\n'"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = text.trim().split("\n");
                let w1 = "";
                let w2 = "";
                let shouldLock = false;
                for (let i = 0; i < lines.length; i++) {
                    const l = lines[i].trim();
                    if (l.startsWith("AVATAR:")) root.avatarUrl = Paths.fileUrl(l.substring(7));
                    else if (l.startsWith("WALL:")) w1 = l.substring(5);
                    else if (l.startsWith("WALL2:")) w2 = l.substring(6);
                    else if (l === "LOCKED:1") shouldLock = true;
                }
                root.fallbackWallpaper = w1 || w2;
                if (shouldLock) root.lock(true);
            }
        }
    }

    // Lightweight network icon check executed only when locking
    Process {
        id: netCheckProc
        command: [
            "sh", "-c",
            "W=0; E=0; " +
            "for p in /sys/class/net/*; do " +
            "  [ -r \"$p/operstate\" ] || continue; " +
            "  [ \"$(cat \"$p/operstate\")\" = \"up\" ] || continue; " +
            "  n=$(basename \"$p\"); " +
            "  case \"$n\" in wl*) W=1 ;; en*|eth*) E=1 ;; esac; " +
            "done; " +
            "if [ \"$W\" = \"1\" ]; then echo wifi; elif [ \"$E\" = \"1\" ]; then echo lan; else echo wifi_off; fi"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const ic = text.trim();
                if (ic) root.networkIcon = ic;
            }
        }
    }

    Process {
        id: sentinelProc
    }

    Process {
        id: lyricsProc
        stdout: StdioCollector {
            onStreamFinished: {
                root.lyricsLoading = false;
                root.lyricsText = text.trim();
            }
        }
        onExited: {
            root.lyricsLoading = false;
        }
    }

    Component.onDestruction: {
        _setMediaConsumer(false);
    }
}
