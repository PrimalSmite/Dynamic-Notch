pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Shared XDG base directories, hostname lookup, and URL encoding helpers.
Singleton {
    id: root

    readonly property string homeDir: Quickshell.env("HOME") || ("/home/" + (Quickshell.env("USER") || "user"))
    readonly property string xdgConfigHome: Quickshell.env("XDG_CONFIG_HOME") || (homeDir + "/.config")
    readonly property string xdgStateHome: Quickshell.env("XDG_STATE_HOME") || (homeDir + "/.local/state")
    readonly property string xdgCacheHome: Quickshell.env("XDG_CACHE_HOME") || (homeDir + "/.cache")
    readonly property string xdgDataHome: Quickshell.env("XDG_DATA_HOME") || (homeDir + "/.local/share")

    readonly property string configDir: xdgConfigHome + "/dynamic-notch"
    readonly property string stateDir: xdgStateHome + "/dynamic-notch"
    readonly property string cacheDir: xdgCacheHome + "/dynamic-notch"

    property string hostname: "linux"

    FileView {
        id: hostFile
        path: "/proc/sys/kernel/hostname"
        printErrors: false
        onLoaded: {
            const h = text().trim();
            if (h) root.hostname = h;
        }
    }

    function fileUrl(path) {
        if (!path) return "";
        const s = String(path);
        if (s.indexOf("file://") === 0 || s.indexOf("image://") === 0) return s;
        return "file://" + s.split("/").map(seg => encodeURIComponent(seg)).join("/");
    }

    function isLocalMediaUrl(s) {
        if (!s) return false;
        const str = String(s);
        return str.indexOf("image://") === 0 || str.indexOf("file://") === 0 || str.indexOf("/") === 0;
    }
}
