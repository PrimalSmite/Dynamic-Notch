pragma Singleton
import QtQuick
import Quickshell
import Quickshell.Io

// Asynchronous file search service for the launcher.
// Uses `fd` (or `fdfind`, with `find` fallback) against $HOME with debouncing,
// stale-process cancellation, and zero idle CPU when inactive.
Singleton {
    id: root

    property var results: []
    property bool searching: false
    property string activeQuery: ""

    property string _pendingQuery: ""
    property int _pendingMax: 15
    property int _runGen: 0
    property int _activeGen: 0
    property bool _queuedRun: false

    readonly property string _home: Paths.homeDir

    function search(query, maxResults) {
        const q = String(query || "").trim();
        if (!q) {
            clear();
            return;
        }
        _pendingQuery = q;
        _pendingMax = Math.max(1, Math.min(50, maxResults || 15));
        searching = true;
        debounceTimer.restart();
    }

    function clear() {
        debounceTimer.stop();
        _runGen += 1;
        _pendingQuery = "";
        _queuedRun = false;
        if (searchProc.running) {
            searchProc.running = false;
        }
        searching = false;
        activeQuery = "";
        results = [];
    }

    function _openPath(target) {
        if (!target) return;
        Quickshell.execDetached([
            "sh", "-c",
            "if command -v gio >/dev/null 2>&1; then exec gio open \"$1\"; else exec xdg-open \"$1\"; fi",
            "_", String(target)
        ]);
    }

    function open(path) {
        _openPath(path);
    }

    function openFolder(item) {
        if (!item) return;
        _openPath(item.isDir ? item.path : item.dirPath);
    }

    Timer {
        id: debounceTimer
        interval: 120
        repeat: false
        onTriggered: root._startSearch()
    }

    function _startSearch() {
        const q = _pendingQuery;
        if (!q) {
            searching = false;
            return;
        }
        if (searchProc.running) {
            _queuedRun = true;
            searchProc.running = false;
            return;
        }
        _runGen += 1;
        _activeGen = _runGen;
        const limit = _pendingMax;
        // Fetch extra candidates so client-side ranking can surface exact/prefix filename matches
        const fetchLimit = Math.min(80, limit * 3);

        const extMatch = /^\*\.([a-zA-Z0-9_.-]+)$/.exec(q);
        if (extMatch) {
            const ext = extMatch[1];
            searchProc.command = [
                "sh", "-c",
                "ext=\"$1\"; home=\"$2\"; lim=\"$3\"; " +
                "if command -v fd >/dev/null 2>&1; then " +
                "  exec fd --color=never --ignore-case --max-depth 6 --max-results \"$lim\" --type f --extension \"$ext\" -- \"\" \"$home\" 2>/dev/null; " +
                "elif command -v fdfind >/dev/null 2>&1; then " +
                "  exec fdfind --color=never --ignore-case --max-depth 6 --max-results \"$lim\" --type f --extension \"$ext\" -- \"\" \"$home\" 2>/dev/null; " +
                "else " +
                "  find \"$home\" -maxdepth 6 " +
                "    \\( -name '.*' -o -name node_modules -o -name target -o -name __pycache__ -o -name .git \\) -prune -o " +
                "    -type f -iname \"*.$ext\" -print 2>/dev/null | head -n \"$lim\"; " +
                "fi",
                "_", ext, _home, String(fetchLimit)
            ];
        } else {
            searchProc.command = [
                "sh", "-c",
                "q=\"$1\"; home=\"$2\"; lim=\"$3\"; " +
                "if command -v fd >/dev/null 2>&1; then " +
                "  exec fd --color=never --ignore-case --fixed-strings --max-depth 6 --max-results \"$lim\" -- \"$q\" \"$home\" 2>/dev/null; " +
                "elif command -v fdfind >/dev/null 2>&1; then " +
                "  exec fdfind --color=never --ignore-case --fixed-strings --max-depth 6 --max-results \"$lim\" -- \"$q\" \"$home\" 2>/dev/null; " +
                "else " +
                "  find \"$home\" -maxdepth 6 " +
                "    \\( -name '.*' -o -name node_modules -o -name target -o -name __pycache__ -o -name .git \\) -prune -o " +
                "    -iname \"*$q*\" \\( -type d -printf '%p/\\n' -o -print \\) 2>/dev/null | head -n \"$lim\"; " +
                "fi",
                "_", q, _home, String(fetchLimit)
            ];
        }
        searchProc.running = true;
    }

    function _iconForFile(name, isDir) {
        if (isDir) return { icon: "folder", color: Theme.blue };
        const dot = name.lastIndexOf(".");
        const ext = dot > 0 ? name.slice(dot + 1).toLowerCase() : "";
        if (["png", "jpg", "jpeg", "webp", "gif", "svg", "bmp", "ico", "avif"].indexOf(ext) >= 0)
            return { icon: "image", color: Theme.purple };
        if (["mp4", "mkv", "webm", "avi", "mov", "flv"].indexOf(ext) >= 0)
            return { icon: "movie", color: Theme.pink };
        if (["mp3", "flac", "wav", "ogg", "m4a", "opus", "aac"].indexOf(ext) >= 0)
            return { icon: "audio_file", color: Theme.teal };
        if (["pdf", "doc", "docx", "odt", "rtf", "txt", "md", "rst"].indexOf(ext) >= 0)
            return { icon: "description", color: Theme.blue };
        if (["xls", "xlsx", "ods", "csv", "tsv"].indexOf(ext) >= 0)
            return { icon: "table_chart", color: Theme.green };
        if (["zip", "tar", "gz", "xz", "bz2", "zst", "7z", "rar"].indexOf(ext) >= 0)
            return { icon: "folder_zip", color: Theme.orange };
        if (["qml", "js", "ts", "py", "rs", "c", "cpp", "h", "hpp", "go", "sh", "bash", "zsh", "lua", "json", "toml", "yaml", "yml", "xml", "html", "css"].indexOf(ext) >= 0)
            return { icon: "code", color: Theme.mint };
        return { icon: "draft", color: Theme.text2 };
    }

    function _parseResults(rawText, query, limit) {
        const lines = rawText.split("\n");
        const homePrefix = _home.endsWith("/") ? _home : (_home + "/");
        const qLow = query.toLowerCase();
        const items = [];

        for (let i = 0; i < lines.length; i++) {
            let p = lines[i].trim();
            if (!p) continue;

            const isDir = p.endsWith("/");
            if (isDir && p.length > 1) p = p.slice(0, -1);

            const slash = p.lastIndexOf("/");
            const name = slash >= 0 ? p.slice(slash + 1) : p;
            const dirPath = slash > 0 ? p.slice(0, slash) : "/";

            let relDir = dirPath;
            if (dirPath === _home) {
                relDir = "~";
            } else if (dirPath.indexOf(homePrefix) === 0) {
                relDir = "~/" + dirPath.slice(homePrefix.length);
            }

            const nLow = name.toLowerCase();
            let rank = 3;
            if (nLow === qLow) rank = 0;
            else if (nLow.indexOf(qLow) === 0) rank = 1;
            else if (nLow.indexOf(qLow) >= 0) rank = 2;

            const depth = relDir.split("/").length;
            const meta = _iconForFile(name, isDir);
            const dot = name.lastIndexOf(".");
            const ext = (!isDir && dot > 0) ? name.slice(dot + 1).toLowerCase() : "";

            items.push({
                path: p,
                name: name,
                relDir: relDir,
                dirPath: dirPath,
                ext: ext,
                isDir: isDir,
                icon: meta.icon,
                iconColor: meta.color,
                _rank: rank,
                _depth: depth
            });
        }

        items.sort((a, b) => {
            if (a._rank !== b._rank) return a._rank - b._rank;
            if (a._depth !== b._depth) return a._depth - b._depth;
            if (a.isDir !== b.isDir) return a.isDir ? -1 : 1;
            return a.name.localeCompare(b.name);
        });

        return items.slice(0, limit);
    }

    Process {
        id: searchProc
        running: false
        stdout: StdioCollector {
            onStreamFinished: {
                if (root._activeGen !== root._runGen) return;
                root.results = root._parseResults(text, root._pendingQuery, root._pendingMax);
                root.activeQuery = root._pendingQuery;
                root.searching = false;
            }
        }
        onExited: {
            if (root._queuedRun) {
                root._queuedRun = false;
                root._startSearch();
            } else if (root._activeGen === root._runGen) {
                root.searching = false;
            }
        }
    }
}
