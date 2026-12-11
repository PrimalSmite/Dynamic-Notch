pragma Singleton
import Quickshell
import Quickshell.Io
import QtQuick

// Wallpaper management service: search images by folder, save selection, and apply.
Singleton {
    id: root

    property var allWalls: []
    property var folders: []
    property string selectedFolder: ""
    property string currentWall: ""
    property string customDir: ""
    property bool active: false
    property bool scanning: false

    // Folder/file pickers rely on an optional dialog tool (zenity or kdialog).
    // Probe once at startup so the panel can explain the limitation instead of
    // silently doing nothing when neither is installed.
    property bool pickerAvailable: true
    property string pickerHint: ""

    Timer {
        id: pickerHintTimer
        interval: 4000
        onTriggered: root.pickerHint = ""
    }

    function _showPickerHint() {
        pickerHint = "Install zenity or kdialog to pick a folder or file";
        pickerHintTimer.restart();
    }

    Process {
        id: pickerProbe
        running: true
        command: ["sh", "-c", "command -v zenity >/dev/null 2>&1 || command -v kdialog >/dev/null 2>&1"]
        onExited: code => { root.pickerAvailable = (code === 0); }
    }

    readonly property var walls: {
        if (!selectedFolder) return allWalls;
        const prefix = selectedFolder.endsWith("/") ? selectedFolder : (selectedFolder + "/");
        return allWalls.filter(w => w.startsWith(prefix));
    }

    readonly property string cacheDir: (Quickshell.env("XDG_CACHE_HOME")
                                        || (Quickshell.env("HOME") + "/.cache")) + "/dynamic-notch"
    readonly property string stateFile: cacheDir + "/wallpaper"
    readonly property string dirFile: cacheDir + "/wallpaper-dir"
    readonly property string legacyStateFile: Quickshell.env("HOME") + "/.cache/dynamic-notch-wallpaper"
    readonly property string legacyDirFile: Quickshell.env("HOME") + "/.cache/dynamic-notch-walldir"

    function fileUrl(path) {
        if (!path) return "";
        if (path.startsWith("file://")) return path;
        // Encode each path segment so '#', '?' and spaces survive the file:// round-trip.
        return "file://" + path.split("/").map((part, i) => i === 0 ? "" : encodeURIComponent(part)).join("/");
    }

    function apply(path) {
        if (!path) return;
        currentWall = path;
        active = true;

        const screensList = Quickshell.screens.map(s => s.name).join("\n");
        const script = '
            W="$1"
            CACHE="$2"
            SCREENS="$3"
            mkdir -p "$CACHE"
            tmp="$CACHE/.wallpaper.tmp.$$"
            printf "%s" "$W" > "$tmp" && mv -f -- "$tmp" "$CACHE/wallpaper"
            ln -sf -- "$W" "$CACHE/current-wallpaper"

            DAEMON=0
            if command -v awww >/dev/null 2>&1; then
                pgrep -x awww-daemon >/dev/null 2>&1 || (awww-daemon >/dev/null 2>&1 & sleep 0.25)
                awww img "$W" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 &
                DAEMON=1
            elif [ -x ~/.local/bin/awww ]; then
                pgrep -x awww-daemon >/dev/null 2>&1 || (~/.local/bin/awww-daemon >/dev/null 2>&1 & sleep 0.25)
                ~/.local/bin/awww img "$W" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 &
                DAEMON=1
            elif [ -x ~/.cargo/bin/awww ]; then
                pgrep -x awww-daemon >/dev/null 2>&1 || (~/.cargo/bin/awww-daemon >/dev/null 2>&1 & sleep 0.25)
                ~/.cargo/bin/awww img "$W" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 &
                DAEMON=1
            elif command -v swww >/dev/null 2>&1; then
                pgrep -x swww-daemon >/dev/null 2>&1 || (swww-daemon >/dev/null 2>&1 & sleep 0.25)
                swww img "$W" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 &
                DAEMON=1
            fi

            if command -v hyprpaper >/dev/null 2>&1 && command -v hyprctl >/dev/null 2>&1; then
                if pgrep -x hyprpaper >/dev/null 2>&1; then
                    DAEMON=1
                    hyprctl hyprpaper preload "$W" >/dev/null 2>&1
                    hyprctl hyprpaper wallpaper ",$W" >/dev/null 2>&1
                    printf "%s\n" "$SCREENS" | while IFS= read -r m; do
                        [ -n "$m" ] && hyprctl hyprpaper wallpaper "$m,$W" >/dev/null 2>&1
                    done
                fi
            fi
            echo "$DAEMON"
        ';
        applyProc.command = ["sh", "-c", script, "_", path, root.cacheDir, screensList];
        applyProc.running = false;
        applyProc.running = true;
    }

    property bool externalDaemonActive: false

    Process {
        id: applyProc
        stdout: StdioCollector {
            onStreamFinished: root.externalDaemonActive = (text.trim() === "1")
        }
    }

    function pickRandom() {
        const list = walls;
        if (list.length === 0) return "";
        let idx = Math.floor(Math.random() * list.length);
        if (list.length > 1 && list[idx] === currentWall)
            idx = (idx + 1) % list.length;
        apply(list[idx]);
        return list[idx];
    }

    function pickFolderDialog() {
        if (!pickerAvailable) {
            _showPickerHint();
            return;
        }
        if (folderPickerProc.running) return;
        folderPickerProc.running = true;
    }

    function pickFileDialog() {
        if (!pickerAvailable) {
            _showPickerHint();
            return;
        }
        if (filePickerProc.running) return;
        filePickerProc.running = true;
    }

    function refresh() {
        if (scanProc.running) return;
        scanning = true;
        scanProc.running = true;
    }

    function rebuildFolders(list) {
        const map = {};
        const order = [];
        for (let i = 0; i < list.length; i++) {
            const p = list[i];
            const slash = p.lastIndexOf("/");
            if (slash <= 0) continue;
            const dir = p.substring(0, slash);
            if (!map[dir]) {
                map[dir] = 0;
                order.push(dir);
            }
            map[dir]++;
        }
        const res = [{ name: "All", path: "", count: list.length }];
        for (let i = 0; i < order.length; i++) {
            const d = order[i];
            const base = d.split("/").pop() || d;
            res.push({
                name: base,
                path: d,
                count: map[d]
            });
        }
        folders = res;
        if (selectedFolder !== "" && !map[selectedFolder])
            selectedFolder = "";
    }

    // Initialize saved wallpaper on startup
    Process {
        id: initProc
        running: true
        command: [
            "sh", "-c",
            "S=\"$1\"; D=\"$2\"; LS=\"$3\"; LD=\"$4\"; " +
            "S_FILE=\"$S\"; D_FILE=\"$D\"; " +
            "[ -f \"$S_FILE\" ] || S_FILE=\"$LS\"; " +
            "[ -f \"$D_FILE\" ] || D_FILE=\"$LD\"; " +
            "if [ -f \"$S_FILE\" ]; then " +
            "  W=$(cat \"$S_FILE\"); " +
            "  [ -f \"$W\" ] && printf 'SAVED:%s\\n' \"$W\"; " +
            "fi; " +
            "if [ -f \"$D_FILE\" ]; then " +
            "  DVAL=$(cat \"$D_FILE\"); " +
            "  [ -d \"$DVAL\" ] && printf 'DIR:%s\\n' \"$DVAL\"; " +
            "fi",
            "_", root.stateFile, root.dirFile, root.legacyStateFile, root.legacyDirFile
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = text.trim().split("\n");
                for (let i = 0; i < lines.length; i++) {
                    const line = lines[i].trim();
                    if (line.startsWith("SAVED:")) {
                        const w = line.substring(6);
                        if (w) {
                            root.currentWall = w;
                            root.active = true;
                        }
                    } else if (line.startsWith("DIR:")) {
                        root.customDir = line.substring(4);
                    }
                }
                root.refresh();
            }
        }
    }

    // Search wallpapers in user and system directories (XDG-aware)
    Process {
        id: scanProc
        command: [
            "sh", "-c",
            "D_FILE=\"$1\"; L_FILE=\"$2\"; " +
            "CUSTOM=$( [ -f \"$D_FILE\" ] && cat \"$D_FILE\" || ( [ -f \"$L_FILE\" ] && cat \"$L_FILE\" ) || true ); " +
            "PIC_DIR=$(xdg-user-dir PICTURES 2>/dev/null || printf '%s' \"${XDG_PICTURES_DIR:-}\"); " +
            "[ \"$PIC_DIR\" = \"$HOME\" ] && PIC_DIR=\"\"; " +
            "for d in \"$CUSTOM\" " +
            "  \"${PIC_DIR:+$PIC_DIR/Wallpapers}\" \"${PIC_DIR:+$PIC_DIR/wallpapers}\" " +
            "  \"$PIC_DIR\" " +
            "  \"${XDG_DATA_HOME:-$HOME/.local/share}/wallpapers\" " +
            "  \"/usr/share/wallpapers\" \"/usr/share/backgrounds\"; do " +
            "  [ -n \"$d\" ] && [ -d \"$d\" ] && find -L \"$d\" -maxdepth 3 -type f " +
            "    \\( -iname '*.jpg' -o -iname '*.jpeg' -o -iname '*.png' -o -iname '*.webp' \\) 2>/dev/null; " +
            "done | awk '!seen[$0]++' | head -n 160",
            "_", root.dirFile, root.legacyDirFile
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                root.scanning = false;
                const list = text.replace(/[\r\n]+$/, "").split("\n").filter(s => s.length > 0);
                root.allWalls = list;
                root.rebuildFolders(list);
            }
        }
    }

    // Folder selection dialog
    Process {
        id: folderPickerProc
        command: [
            "sh", "-c",
            "if command -v zenity >/dev/null 2>&1; then " +
            "  zenity --file-selection --directory --title='Select Wallpaper Folder' 2>/dev/null; " +
            "elif command -v kdialog >/dev/null 2>&1; then " +
            "  kdialog --getexistingdirectory \"$HOME\" --title 'Select Wallpaper Folder' 2>/dev/null; " +
            "fi"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const picked = text.replace(/[\r\n]+$/, "");
                if (!picked) return;
                root.customDir = picked;
                root.selectedFolder = picked;
                Quickshell.execDetached(["sh", "-c", "mkdir -p \"$1\" && tmp=\"$3.tmp.$$\" && printf '%s' \"$2\" > \"$tmp\" && mv -f -- \"$tmp\" \"$3\"", "_", root.cacheDir, picked, root.dirFile]);
                root.refresh();
            }
        }
    }

    // Single wallpaper file selection dialog
    Process {
        id: filePickerProc
        command: [
            "sh", "-c",
            "if command -v zenity >/dev/null 2>&1; then " +
            "  zenity --file-selection --title='Select Wallpaper Image' --file-filter='Images | *.png *.jpg *.jpeg *.webp' 2>/dev/null; " +
            "elif command -v kdialog >/dev/null 2>&1; then " +
            "  kdialog --getopenfilename \"$HOME\" 'Image Files (*.png *.jpg *.jpeg *.webp)' 2>/dev/null; " +
            "fi"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const picked = text.replace(/[\r\n]+$/, "");
                if (!picked) return;
                if (root.allWalls.indexOf(picked) < 0) {
                    root.allWalls = [picked].concat(root.allWalls);
                    root.rebuildFolders(root.allWalls);
                }
                root.apply(picked);
            }
        }
    }
}
