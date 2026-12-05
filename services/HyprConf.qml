pragma Singleton
import Quickshell
import Quickshell.Io
import Quickshell.Hyprland
import QtQuick

// Hyprland & System Settings service:
// - Manages standalone SettingsWindow state (windowOpen, activeCategory)
// - Reads live Hyprland options (hyprctl getoption -j), monitors, and binds
// - Applies changes immediately via hyprctl keyword
// - Persists overrides to $XDG_CONFIG_HOME/dynamic-notch/hyprland-settings.json
// - Syncs matching variables to $XDG_CONFIG_HOME/hypr/variables.lua and hyprland-gui.lua
Singleton {
    id: root

    // ── Standalone Window State ──
    property bool windowOpen: false
    property string activeCategory: "island"

    function openWindow(category) {
        if (category && typeof category === "string" && category.length > 0)
            activeCategory = category;
        windowOpen = true;
    }

    function closeWindow() {
        windowOpen = false;
        binds = [];
    }

    function toggleWindow(category) {
        if (windowOpen) {
            if (category && typeof category === "string" && category.length > 0 && activeCategory !== category) {
                activeCategory = category;
            } else {
                windowOpen = false;
            }
        } else {
            openWindow(category || activeCategory);
        }
    }

    // ── Paths ──
    readonly property string xdgConfigDir: Quickshell.env("XDG_CONFIG_HOME") || (Quickshell.env("HOME") + "/.config")
    readonly property string configDir: xdgConfigDir + "/dynamic-notch"
    readonly property string profilePath: configDir + "/hyprland-settings.json"
    readonly property string hyprDir: xdgConfigDir + "/hypr"
    readonly property string varsLuaPath: hyprDir + "/variables.lua"
    readonly property string guiLuaPath: hyprDir + "/hyprland-gui.lua"

    // ── Hyprland Live State ──
    property string hyprVersion: ""
    property var monitors: []
    property var guiLuaMonitors: ({})
    property var binds: []
    property bool loading: false

    // Windows & Layout
    property string layout: "scrolling"
    property int gapsIn: 10
    property int gapsOut: 25
    property int gapsWorkspaces: 20
    property int borderSize: 1
    property bool allowTearing: true

    // Scrolling layout
    property real scrollingColumnWidth: 0.5
    property bool scrollingFollowFocus: true
    property bool scrollingFullscreenOneCol: true

    // Dwindle layout
    property bool dwindlePreserveSplit: true
    property bool dwindleSmartSplit: false
    property bool dwindleSmartResizing: true

    // Decoration
    property int rounding: 20
    property real activeOpacity: 1.0
    property real inactiveOpacity: 1.0
    property bool blurEnabled: true
    property int blurSize: 8
    property int blurPasses: 2
    property bool blurXray: false
    property bool blurPopups: true
    property bool blurSpecial: false
    property bool blurInputMethods: true
    property bool shadowEnabled: true
    property int shadowRange: 15
    property int shadowRenderPower: 4

    // Animations & Render
    property bool animationsEnabled: true
    property bool animateManualResizes: false
    property bool animateMouseDragging: false
    property int vrr: 2
    property int directScanout: 1
    property bool noHardwareCursors: false
    property bool mouseMoveDpms: true
    property bool keyPressDpms: true

    // Input
    property string kbLayout: "us,ru"
    property string kbOptions: "grp:alt_shift_toggle"
    property int repeatDelay: 250
    property int repeatRate: 35
    property bool numlockByDefault: false
    property int followMouse: 1
    property real mouseSensitivity: 0.0
    property string accelProfile: "adaptive"
    property bool naturalScroll: false
    property bool touchpadNaturalScroll: true
    property bool touchpadDisableTyping: true

    // Cursor & Variables.lua Apps
    property string cursorTheme: "Bibata-Modern-Ice"
    property int cursorSize: 24
    property string appTerminal: "foot"
    property string appBrowser: "firefox"
    property string appEditor: "codium"
    property string appFileExplorer: "luciole"
    property string appAudioSettings: "pavucontrol"
    property int volumeStep: 10
    property int volumeMax: 100

    // Saved overrides map { "general:gaps_in": 10, ... }
    property var _overrides: ({})
    property var _monitorOverrides: ({})
    property bool _profileLoaded: false

    // Batch queue for throttled live hyprctl keyword calls (~35Hz while dragging sliders)
    property var _pendingKeywords: ({})

    Timer {
        id: keywordFlushTimer
        interval: 28
        repeat: false
        onTriggered: root._flushKeywords()
    }

    Timer {
        id: profileSaveTimer
        interval: 400
        repeat: false
        onTriggered: root._writeProfileNow()
    }

    function setOption(opt, val, varKey) {
        _pendingKeywords[opt] = val;
        _overrides[opt] = val;
        if (!keywordFlushTimer.running) keywordFlushTimer.start();
        profileSaveTimer.restart();
        if (varKey) updateVariableLua(varKey, val);
    }

    property bool hasLuaConfig: false
    Process {
        id: luaDetectProc
        running: true
        command: ["sh", "-c", "[ -f \"$1/hyprland.lua\" ] && echo 1 || echo 0", "_", root.hyprDir]
        stdout: StdioCollector {
            onStreamFinished: root.hasLuaConfig = (text.trim() === "1")
        }
        onExited: initProfileProc.running = true
    }

    function _toLuaVal(v) {
        if (typeof v === "boolean") return v ? "true" : "false";
        if (typeof v === "number") return isFinite(v) ? String(v) : "0";
        return "\"" + String(v)
            .replace(/\\/g, "\\\\")
            .replace(/"/g, "\\\"")
            .replace(/\n/g, "\\n")
            .replace(/\r/g, "\\r")
            .replace(/\0/g, "") + "\"";
    }

    function _toHyprKeywordVal(v) {
        if (typeof v === "boolean") return v ? "1" : "0";
        return String(v).replace(/[;\r\n\0]/g, " ");
    }

    function _applyKeywordMap(map) {
        const keys = Object.keys(map);
        if (keys.length === 0) return;
        const safeKeyRe = /^[a-zA-Z0-9_:.-]+$/;
        if (hasLuaConfig) {
            const pairs = [];
            for (let i = 0; i < keys.length; i++) {
                const k = keys[i];
                if (!safeKeyRe.test(k)) continue;
                const dotKey = k.replace(/:/g, ".");
                pairs.push("[\"" + dotKey + "\"] = " + _toLuaVal(map[k]));
            }
            if (pairs.length > 0)
                Quickshell.execDetached(["hyprctl", "-r", "eval", "hl.config({ " + pairs.join(", ") + " })"]);
        } else {
            const cmds = [];
            for (let i = 0; i < keys.length; i++) {
                const k = keys[i];
                if (!safeKeyRe.test(k)) continue;
                cmds.push("keyword " + k + " " + _toHyprKeywordVal(map[k]));
            }
            if (cmds.length > 0)
                Quickshell.execDetached(["hyprctl", "--batch", cmds.join(" ; ")]);
        }
    }

    function _flushKeywords() {
        const map = _pendingKeywords;
        _pendingKeywords = ({});
        _applyKeywordMap(map);
    }

    function applyAllOverrides() {
        _applyKeywordMap(_overrides);
    }

    function applyCursor(theme, size) {
        cursorTheme = theme;
        cursorSize = size;
        Quickshell.execDetached(["sh", "-c",
            "hyprctl setcursor \"$1\" \"$2\" >/dev/null 2>&1; " +
            "gsettings set org.gnome.desktop.interface cursor-theme \"$1\" >/dev/null 2>&1; " +
            "gsettings set org.gnome.desktop.interface cursor-size \"$2\" >/dev/null 2>&1",
            "_", String(theme), String(size)
        ]);
        if (hasLuaConfig) {
            updateVariableLua("cursorTheme", theme);
            updateVariableLua("cursorSize", size);
        }
    }

    function applyMonitor(cfg) {
        if (!cfg || !cfg.name) return;
        if (hasLuaConfig) {
            const fields = ["output = " + _toLuaVal(cfg.name), "disabled = " + (cfg.disabled ? "true" : "false")];
            if (!cfg.disabled) {
                if (cfg.mode) fields.push("mode = " + _toLuaVal(cfg.mode));
                if (cfg.position) fields.push("position = " + _toLuaVal(cfg.position));
                if (cfg.scale !== undefined) fields.push("scale = " + Number(cfg.scale));
                if (cfg.transform !== undefined && cfg.transform !== 0) fields.push("transform = " + Math.round(cfg.transform));
                if (cfg.bitdepth !== undefined) fields.push("bitdepth = " + Math.round(cfg.bitdepth));
                if (cfg.vrr !== undefined) fields.push("vrr = " + Math.round(cfg.vrr));
                if (cfg.cm && cfg.cm.length > 0) fields.push("cm = " + _toLuaVal(cfg.cm));
                if (cfg.sdrbrightness !== undefined) fields.push("sdrbrightness = " + Number(cfg.sdrbrightness).toFixed(2));
                if (cfg.sdrsaturation !== undefined) fields.push("sdrsaturation = " + Number(cfg.sdrsaturation).toFixed(2));
                if (cfg.sdr_min_luminance !== undefined) fields.push("sdr_min_luminance = " + Number(cfg.sdr_min_luminance).toFixed(3));
                if (cfg.sdr_max_luminance !== undefined) fields.push("sdr_max_luminance = " + Math.round(cfg.sdr_max_luminance));
                if (cfg.min_luminance !== undefined && Number(cfg.min_luminance) >= 0) fields.push("min_luminance = " + Number(cfg.min_luminance).toFixed(3));
                if (cfg.max_luminance !== undefined && Math.round(cfg.max_luminance) >= 0) fields.push("max_luminance = " + Math.round(cfg.max_luminance));
                if (cfg.max_avg_luminance !== undefined && Math.round(cfg.max_avg_luminance) >= 0) fields.push("max_avg_luminance = " + Math.round(cfg.max_avg_luminance));
            }
            Quickshell.execDetached(["hyprctl", "-r", "eval", "hl.monitor({ " + fields.join(", ") + " })"]);
            _pendingGuiMon[cfg.name] = cfg;
            guiMonFlushTimer.restart();
        } else {
            let spec = cfg.name + ",";
            if (cfg.disabled) {
                spec += "disable";
            } else {
                spec += (cfg.mode || "preferred") + "," + (cfg.position || "auto") + "," + (cfg.scale !== undefined ? Number(cfg.scale) : "auto");
                if (cfg.transform !== undefined && cfg.transform !== 0) spec += ",transform," + Math.round(cfg.transform);
                if (cfg.bitdepth !== undefined) spec += ",bitdepth," + Math.round(cfg.bitdepth);
                if (cfg.vrr !== undefined) spec += ",vrr," + Math.round(cfg.vrr);
                if (cfg.cm && cfg.cm.length > 0) spec += ",cm," + cfg.cm;
                if (cfg.sdrbrightness !== undefined) spec += ",sdrbrightness," + Number(cfg.sdrbrightness).toFixed(2);
                if (cfg.sdrsaturation !== undefined) spec += ",sdrsaturation," + Number(cfg.sdrsaturation).toFixed(2);
            }
            Quickshell.execDetached(["hyprctl", "keyword", "monitor", spec]);
        }
        _monitorOverrides[cfg.name] = cfg;
        saveProfile();
        refreshMonitorsTimer.restart();
    }

    property var _pendingGuiMon: ({})
    Timer {
        id: guiMonFlushTimer
        interval: 450
        repeat: false
        onTriggered: {
            const names = Object.keys(root._pendingGuiMon);
            for (let i = 0; i < names.length; i++) {
                root.syncMonitorGuiLua(root._pendingGuiMon[names[i]]);
            }
            root._pendingGuiMon = ({});
        }
    }

    Timer {
        id: refreshMonitorsTimer
        interval: 550
        repeat: false
        onTriggered: root.refreshMonitors()
    }

    // ── Persistence: JSON Profile ──
    Process {
        id: initProfileProc
        running: false
        command: ["sh", "-c", "mkdir -p \"$1\" && if [ ! -f \"$2\" ]; then printf '%s' '{}' > \"$2\"; fi", "sh", root.configDir, root.profilePath]
        onExited: {
            profileFile.path = root.profilePath;
        }
    }

    FileView {
        id: profileFile
        path: ""
        onLoaded: {
            try {
                const txt = profileFile.text();
                if (!txt || !txt.trim()) return;
                const data = JSON.parse(txt);
                if (data.overrides && typeof data.overrides === "object")
                    root._overrides = data.overrides;
                if (data.monitors && typeof data.monitors === "object")
                    root._monitorOverrides = data.monitors;
                if (!root._profileLoaded) {
                    root._profileLoaded = true;
                    root.applyAllOverrides();
                }
            } catch (e) {
                console.log("[HyprConf] Profile load error:", e);
            }
        }
    }

    function saveProfile() {
        profileSaveTimer.restart();
    }

    function _writeProfileNow() {
        const json = JSON.stringify({
            overrides: root._overrides,
            monitors: root._monitorOverrides
        }, null, 2);
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$3.tmp.$$\" && printf '%s' \"$2\" > \"$tmp\" && mv -f \"$tmp\" \"$3\"",
            "sh", root.configDir, json, root.profilePath
        ]);
    }

    // ── Debounced & Atomic Sync of $XDG_CONFIG_HOME/hypr/variables.lua ──
    property var _pendingVarsLua: ({})
    Timer {
        id: varsLuaFlushTimer
        interval: 450
        repeat: false
        onTriggered: root._flushVarsLua()
    }

    function updateVariableLua(key, val, immediate) {
        if (!key) return;
        _pendingVarsLua[key] = val;
        if (immediate) {
            varsLuaFlushTimer.stop();
            _flushVarsLua();
        } else {
            varsLuaFlushTimer.restart();
        }
    }

    function _flushVarsLua() {
        const updates = _pendingVarsLua;
        const keys = Object.keys(updates);
        if (keys.length === 0) return;
        _pendingVarsLua = ({});
        const py =
            "import re, sys, os, json\n" +
            "p = os.path.expanduser(sys.argv[1])\n" +
            "updates = json.loads(sys.argv[2])\n" +
            "if not os.path.exists(p): sys.exit(0)\n" +
            "with open(p, 'r', encoding='utf-8') as f: txt = f.read()\n" +
            "if not txt.strip(): sys.exit(0)\n" +
            "def esc_lua(s):\n" +
            "    return str(s).replace('\\\\', '\\\\\\\\').replace('\"', '\\\\\"').replace('\\n', '\\\\n').replace('\\r', '\\\\r').replace('\\0', '')\n" +
            "changed = False\n" +
            "for k, val in updates.items():\n" +
            "    if isinstance(val, bool): v = 'true' if val else 'false'\n" +
            "    elif isinstance(val, (int, float)): v = str(val)\n" +
            "    else: v = '\"' + esc_lua(val) + '\"'\n" +
            "    pat = re.compile(r'^(\\s*' + re.escape(k) + r'\\s*=\\s*)([^,\\n]+)(,?.*)$', re.M)\n" +
            "    if pat.search(txt):\n" +
            "        txt = pat.sub(lambda m: m.group(1) + v + m.group(3), txt, count=1)\n" +
            "        changed = True\n" +
            "if changed:\n" +
            "    tmp = f'{p}.tmp.{os.getpid()}'\n" +
            "    with open(tmp, 'w', encoding='utf-8') as f: f.write(txt)\n" +
            "    os.replace(tmp, p)\n";
        Quickshell.execDetached(["python3", "-c", py, varsLuaPath, JSON.stringify(updates)]);
    }

    // ── Atomic Sync of $XDG_CONFIG_HOME/hypr/hyprland/input.lua (kb_layout & kb_options) ──
    function setKeyboardConfig(layoutStr, optionsStr) {
        if (layoutStr !== undefined && layoutStr !== null) {
            kbLayout = String(layoutStr).trim();
            setOption("input:kb_layout", kbLayout);
        }
        if (optionsStr !== undefined && optionsStr !== null) {
            kbOptions = String(optionsStr).trim();
            setOption("input:kb_options", kbOptions);
        }
        const py =
            "import re, sys, os\n" +
            "p = os.path.expanduser(sys.argv[1])\n" +
            "def esc_lua(s):\n" +
            "    return str(s).replace('\\\\', '\\\\\\\\').replace('\"', '\\\\\"').replace('\\n', '\\\\n').replace('\\r', '\\\\r').replace('\\0', '')\n" +
            "lay, opt = esc_lua(sys.argv[2]), esc_lua(sys.argv[3])\n" +
            "if not os.path.exists(p): sys.exit(0)\n" +
            "with open(p, 'r', encoding='utf-8') as f: txt = f.read()\n" +
            "txt = re.sub(r'^(\\s*kb_layout\\s*=\\s*)\"[^\"]*\"', lambda m: m.group(1) + '\"' + lay + '\"', txt, count=1, flags=re.M)\n" +
            "txt = re.sub(r'^(\\s*kb_options\\s*=\\s*)\"[^\"]*\"', lambda m: m.group(1) + '\"' + opt + '\"', txt, count=1, flags=re.M)\n" +
            "tmp = f'{p}.tmp.{os.getpid()}'\n" +
            "with open(tmp, 'w', encoding='utf-8') as f: f.write(txt)\n" +
            "os.replace(tmp, p)\n";
        Quickshell.execDetached(["python3", "-c", py, hyprDir + "/hyprland/input.lua", kbLayout, kbOptions]);
    }

    // ── System-Wide Font Application (GTK3, GTK4, gsettings, Qt5ct, Qt6ct) ──
    property string _pendingFontFam: ""
    property int _pendingFontSize: 13
    Timer {
        id: sysFontTimer
        interval: 250
        repeat: false
        onTriggered: {
            const fam = String(root._pendingFontFam || "").replace(/[\r\n"\0]/g, "").trim();
            const sz = Math.max(8, Math.min(32, Math.round(root._pendingFontSize || 13)));
            if (!fam) return;
            const py =
                "import os, re, sys, subprocess\n" +
                "fam = re.sub(r'[\\r\\n\"\\0]', '', sys.argv[1]).strip()\n" +
                "if not fam: sys.exit(0)\n" +
                "sz, xdg = sys.argv[2], sys.argv[3]\n" +
                "font_spec = f'{fam} {sz}'\n" +
                "for key in ['font-name', 'document-font-name']:\n" +
                "    subprocess.run(['gsettings', 'set', 'org.gnome.desktop.interface', key, font_spec], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n" +
                "for sub in ['gtk-3.0/settings.ini', 'gtk-4.0/settings.ini']:\n" +
                "    p = os.path.join(xdg, sub)\n" +
                "    os.makedirs(os.path.dirname(p), exist_ok=True)\n" +
                "    txt = open(p, encoding='utf-8').read() if os.path.exists(p) else '[Settings]\\n'\n" +
                "    repl = f'gtk-font-name={font_spec}'\n" +
                "    if re.search(r'^gtk-font-name\\s*=', txt, re.M):\n" +
                "        txt = re.sub(r'^gtk-font-name\\s*=.*$', lambda _: repl, txt, flags=re.M)\n" +
                "    else:\n" +
                "        if '[Settings]' not in txt: txt = '[Settings]\\n' + txt\n" +
                "        txt = txt.rstrip() + '\\n' + repl + '\\n'\n" +
                "    tmp = f'{p}.tmp.{os.getpid()}'\n" +
                "    open(tmp, 'w', encoding='utf-8').write(txt)\n" +
                "    os.replace(tmp, p)\n" +
                "for sub in ['qt6ct/qt6ct.conf', 'qt5ct/qt5ct.conf']:\n" +
                "    p = os.path.join(xdg, sub)\n" +
                "    if not os.path.exists(p): continue\n" +
                "    txt = open(p, encoding='utf-8').read()\n" +
                "    qfont = f'\"{fam},{sz},-1,5,400,0,0,0,0,0,0,0,0,0,0,1\"'\n" +
                "    if re.search(r'^general\\s*=', txt, re.M):\n" +
                "        qrepl = f'general={qfont}'\n" +
                "        txt = re.sub(r'^general\\s*=.*$', lambda _: qrepl, txt, flags=re.M)\n" +
                "        tmp = f'{p}.tmp.{os.getpid()}'\n" +
                "        open(tmp, 'w', encoding='utf-8').write(txt)\n" +
                "        os.replace(tmp, p)\n";
            Quickshell.execDetached(["python3", "-c", py, fam, String(sz), root.xdgConfigDir]);
        }
    }

    function applySystemFont(family, size) {
        _pendingFontFam = family || IslandPrefs.fontFamily;
        _pendingFontSize = size || IslandPrefs.fontSize;
        sysFontTimer.restart();
    }

    // ── Keybind CRUD (variables.lua + keybinds.lua, serialized & atomic) ──
    property var _keybindWriteQueue: []
    Process {
        id: keybindWriteProc
        onExited: {
            if (root._keybindWriteQueue.length > 0) {
                const nextCmd = root._keybindWriteQueue.shift();
                keybindWriteProc.command = nextCmd;
                keybindWriteProc.running = true;
            } else {
                reloadAndRefreshBindsTimer.restart();
            }
        }
    }

    function _enqueueKeybindWrite(cmd) {
        if (keybindWriteProc.running) {
            _keybindWriteQueue.push(cmd);
        } else {
            keybindWriteProc.command = cmd;
            keybindWriteProc.running = true;
        }
    }

    function addKeybind(keys, cmd) {
        const k = String(keys || "").trim();
        const c = String(cmd || "").trim();
        if (!k || !c) return;
        const py =
            "import os, sys\n" +
            "p = os.path.expanduser(sys.argv[1])\n" +
            "def esc_lua(s):\n" +
            "    return str(s).replace('\\\\', '\\\\\\\\').replace('\"', '\\\\\"').replace('\\n', '\\\\n').replace('\\r', '\\\\r').replace('\\0', '')\n" +
            "k, c = esc_lua(sys.argv[2]), esc_lua(sys.argv[3])\n" +
            "if not os.path.exists(p): sys.exit(0)\n" +
            "txt = open(p, encoding='utf-8').read()\n" +
            "line = f'hl.bind(\"{k}\", hl.dsp.exec_cmd(\"{c}\"))\\n'\n" +
            "if txt and not txt.endswith('\\n'): txt += '\\n'\n" +
            "txt += line\n" +
            "tmp = f'{p}.tmp.{os.getpid()}'\n" +
            "open(tmp, 'w', encoding='utf-8').write(txt)\n" +
            "os.replace(tmp, p)\n";
        _enqueueKeybindWrite(["python3", "-c", py, hyprDir + "/hyprland/keybinds.lua", k, c]);
    }

    function editKeybind(item, newKeys, newCmd) {
        if (!item) return;
        const k = String(newKeys || "").trim();
        if (!k) return;
        if (item.source === "vars" && item.varKey) {
            updateVariableLua(item.varKey, k, true);
            reloadAndRefreshBindsTimer.restart();
            return;
        }
        if (item.source === "keybinds" && item.lineNo > 0) {
            const c = String(newCmd !== undefined ? newCmd : item.cmd || "").trim();
            const isIpc = !!item.isIpc;
            const py =
                "import os, sys\n" +
                "p = os.path.expanduser(sys.argv[1])\n" +
                "ln = int(sys.argv[2]) - 1\n" +
                "def esc_lua(s):\n" +
                "    return str(s).replace('\\\\', '\\\\\\\\').replace('\"', '\\\\\"').replace('\\n', '\\\\n').replace('\\r', '\\\\r').replace('\\0', '')\n" +
                "k, c = esc_lua(sys.argv[3]), esc_lua(sys.argv[4])\n" +
                "is_ipc = sys.argv[5] == '1'\n" +
                "if not os.path.exists(p): sys.exit(0)\n" +
                "lines = open(p, encoding='utf-8').readlines()\n" +
                "if 0 <= ln < len(lines):\n" +
                "    if is_ipc:\n" +
                "        lines[ln] = f'hl.bind(\"{k}\", hl.dsp.exec_cmd(island_ipc .. \"{c}\"))\\n'\n" +
                "    else:\n" +
                "        lines[ln] = f'hl.bind(\"{k}\", hl.dsp.exec_cmd(\"{c}\"))\\n'\n" +
                "    tmp = f'{p}.tmp.{os.getpid()}'\n" +
                "    open(tmp, 'w', encoding='utf-8').writelines(lines)\n" +
                "    os.replace(tmp, p)\n";
            _enqueueKeybindWrite(["python3", "-c", py, hyprDir + "/hyprland/keybinds.lua", String(item.lineNo), k, c, isIpc ? "1" : "0"]);
        }
    }

    function deleteKeybind(item) {
        if (!item) return;
        if (item.source === "vars" && item.varKey) {
            updateVariableLua(item.varKey, "", true);
            reloadAndRefreshBindsTimer.restart();
            return;
        }
        if (item.source === "keybinds" && item.lineNo > 0) {
            const py =
                "import os, sys\n" +
                "p = os.path.expanduser(sys.argv[1])\n" +
                "ln = int(sys.argv[2]) - 1\n" +
                "if not os.path.exists(p): sys.exit(0)\n" +
                "lines = open(p, encoding='utf-8').readlines()\n" +
                "if 0 <= ln < len(lines):\n" +
                "    del lines[ln]\n" +
                "    tmp = f'{p}.tmp.{os.getpid()}'\n" +
                "    open(tmp, 'w', encoding='utf-8').writelines(lines)\n" +
                "    os.replace(tmp, p)\n";
            _enqueueKeybindWrite(["python3", "-c", py, hyprDir + "/hyprland/keybinds.lua", String(item.lineNo)]);
        }
    }

    Timer {
        id: reloadAndRefreshBindsTimer
        interval: 120
        repeat: false
        onTriggered: {
            Quickshell.execDetached(["hyprctl", "reload"]);
            root.refreshBinds();
        }
    }

    function syncMonitorGuiLua(cfg) {
        if (!cfg || !cfg.name) return;
        const py =
            "import re, sys, os, json, subprocess, time\n" +
            "p = os.path.expanduser(sys.argv[1])\n" +
            "cfg = json.loads(sys.argv[2])\n" +
            "if not os.path.exists(p): sys.exit(0)\n" +
            "def esc_lua(s):\n" +
            "    return str(s).replace('\\\\', '\\\\\\\\').replace('\"', '\\\\\"').replace('\\n', '\\\\n').replace('\\r', '\\\\r').replace('\\0', '')\n" +
            "with open(p, 'r', encoding='utf-8') as f: txt = f.read()\n" +
            "name_esc = esc_lua(cfg['name'])\n" +
            "block = 'hl.monitor({\\n'\n" +
            "block += f'    output = \"{name_esc}\",\\n'\n" +
            "block += f'    disabled = {\"true\" if cfg.get(\"disabled\") else \"false\"},\\n'\n" +
            "if not cfg.get('disabled'):\n" +
            "    if cfg.get('mode'): block += f'    mode = \"{esc_lua(cfg[\"mode\"])}\",\\n'\n" +
            "    if cfg.get('position'): block += f'    position = \"{esc_lua(cfg[\"position\"])}\",\\n'\n" +
            "    if cfg.get('scale') is not None: block += f'    scale = {float(cfg[\"scale\"])},\\n'\n" +
            "    if cfg.get('transform') is not None and int(cfg['transform']) != 0: block += f'    transform = {int(cfg[\"transform\"])},\\n'\n" +
            "    if cfg.get('bitdepth') is not None: block += f'    bitdepth = {int(cfg[\"bitdepth\"])},\\n'\n" +
            "    if cfg.get('vrr') is not None: block += f'    vrr = {int(cfg[\"vrr\"])},\\n'\n" +
            "    if cfg.get('cm'): block += f'    cm = \"{esc_lua(cfg[\"cm\"])}\",\\n'\n" +
            "    if cfg.get('sdrbrightness') is not None: block += f'    sdrbrightness = {float(cfg[\"sdrbrightness\"]):.2f},\\n'\n" +
            "    if cfg.get('sdrsaturation') is not None: block += f'    sdrsaturation = {float(cfg[\"sdrsaturation\"]):.2f},\\n'\n" +
            "    if cfg.get('sdr_min_luminance') is not None: block += f'    sdr_min_luminance = {float(cfg[\"sdr_min_luminance\"]):.3g},\\n'\n" +
            "    if cfg.get('sdr_max_luminance') is not None: block += f'    sdr_max_luminance = {int(round(cfg[\"sdr_max_luminance\"]))},\\n'\n" +
            "    if cfg.get('min_luminance') is not None and float(cfg['min_luminance']) >= 0: block += f'    min_luminance = {float(cfg[\"min_luminance\"]):.3g},\\n'\n" +
            "    if cfg.get('max_luminance') is not None and int(round(cfg['max_luminance'])) >= 0: block += f'    max_luminance = {int(round(cfg[\"max_luminance\"]))},\\n'\n" +
            "    if cfg.get('max_avg_luminance') is not None and int(round(cfg['max_avg_luminance'])) >= 0: block += f'    max_avg_luminance = {int(round(cfg[\"max_avg_luminance\"]))},\\n'\n" +
            "block += '})'\n" +
            "pat = re.compile(r'hl\\.monitor\\(\\{[^}]*output\\s*=\\s*\"' + re.escape(name_esc) + r'\"[^}]*\\}\\)', re.S)\n" +
            "if pat.search(txt):\n" +
            "    new_txt = pat.sub(lambda _: block, txt, count=1)\n" +
            "    if new_txt == txt: sys.exit(0)\n" +
            "    was_disabled = False\n" +
            "    try:\n" +
            "        out = subprocess.check_output(['hyprctl', 'getoption', 'misc:disable_autoreload', '-j'], stderr=subprocess.DEVNULL)\n" +
            "        opt = json.loads(out)\n" +
            "        was_disabled = bool(opt.get('bool', opt.get('int', 0)))\n" +
            "    except Exception: pass\n" +
            "    if not was_disabled:\n" +
            "        subprocess.run(['hyprctl', 'keyword', 'misc:disable_autoreload', 'true'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n" +
            "    try:\n" +
            "        tmp = f'{p}.tmp.{os.getpid()}'\n" +
            "        with open(tmp, 'w', encoding='utf-8') as f: f.write(new_txt)\n" +
            "        os.replace(tmp, p)\n" +
            "        if not was_disabled:\n" +
            "            time.sleep(0.25)\n" +
            "    finally:\n" +
            "        if not was_disabled:\n" +
            "            subprocess.run(['hyprctl', 'keyword', 'misc:disable_autoreload', 'false'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n";
        Quickshell.execDetached(["python3", "-c", py, guiLuaPath, JSON.stringify(cfg)]);
    }

    // ── Read Live Hyprland State ──
    function refreshAll() {
        loading = true;
        refreshOptions();
        refreshMonitors();
        refreshBinds();
        refreshVersion();
        readVarsLua();
    }

    function refreshVersion() {
        verProc.running = false;
        verProc.running = true;
    }

    function refreshMonitors() {
        guiLuaMonProc.running = false;
        guiLuaMonProc.running = true;
        monProc.running = false;
        monProc.running = true;
    }

    function refreshBinds() {
        bindsProc.running = false;
        bindsProc.running = true;
    }

    function refreshOptions() {
        optsProc.running = false;
        optsProc.running = true;
    }

    function readVarsLua() {
        varsReadProc.running = false;
        varsReadProc.running = true;
    }

    Process {
        id: verProc
        command: ["hyprctl", "version", "-j"]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    const obj = JSON.parse(text);
                    root.hyprVersion = obj.tag || obj.branch || "";
                } catch (e) {}
            }
        }
    }

    Process {
        id: guiLuaMonProc
        command: [
            "python3", "-c",
            "import re, json, os, sys\n" +
            "p = os.path.join(sys.argv[1], 'hyprland-gui.lua')\n" +
            "res = {}\n" +
            "if os.path.exists(p):\n" +
            "    txt = open(p, encoding='utf-8').read()\n" +
            "    for m in re.finditer(r'hl\\.monitor\\(\\{([^}]*)\\}\\)', txt, re.S):\n" +
            "        blk = m.group(1)\n" +
            "        om = re.search(r'output\\s*=\\s*\"([^\"]+)\"', blk)\n" +
            "        if not om: continue\n" +
            "        cfg = {}\n" +
            "        for k in ['bitdepth','vrr','transform','sdrbrightness','sdrsaturation','sdr_min_luminance','sdr_max_luminance','min_luminance','max_luminance','max_avg_luminance','scale']:\n" +
            "            nm = re.search(r'\\b' + k + r'\\s*=\\s*([0-9.]+)', blk)\n" +
            "            if nm: cfg[k] = float(nm.group(1)) if '.' in nm.group(1) else int(nm.group(1))\n" +
            "        cm = re.search(r'\\bcm\\s*=\\s*\"([^\"]+)\"', blk)\n" +
            "        if cm: cfg['cm'] = cm.group(1)\n" +
            "        res[om.group(1)] = cfg\n" +
            "print(json.dumps(res))",
            root.hyprDir
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    const obj = JSON.parse(text);
                    if (obj && typeof obj === "object") root.guiLuaMonitors = obj;
                } catch (e) {}
            }
        }
    }

    Process {
        id: monProc
        command: ["hyprctl", "monitors", "all", "-j"]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    const arr = JSON.parse(text);
                    if (Array.isArray(arr)) root.monitors = arr;
                } catch (e) {}
            }
        }
    }

    Process {
        id: bindsProc
        command: [
            "python3", "-c",
            "import re, json, os, sys\n" +
            "vp = os.path.join(sys.argv[1], 'variables.lua')\n" +
            "kp = os.path.join(sys.argv[1], 'hyprland/keybinds.lua')\n" +
            "out = []\n" +
            "var_labels = {\n" +
            "    'kbTerminal': ('Apps', 'Open Terminal'),\n" +
            "    'kbBrowser': ('Apps', 'Open Browser'),\n" +
            "    'kbFileExplorer': ('Apps', 'File Manager'),\n" +
            "    'kbCloseWindow': ('Windows', 'Close Window'),\n" +
            "    'kbWindowFullscreen': ('Windows', 'Fullscreen'),\n" +
            "    'kbWindowBorderedFullscreen': ('Windows', 'Maximize Window'),\n" +
            "    'kbToggleWindowFloating': ('Windows', 'Toggle Floating'),\n" +
            "    'kbPinWindow': ('Windows', 'Pin Window'),\n" +
            "    'kbWindowPip': ('Windows', 'Picture-in-Picture (PiP)'),\n" +
            "    'kbMoveWindow': ('Windows', 'Move Window'),\n" +
            "    'kbResizeWindow': ('Windows', 'Resize Window'),\n" +
            "    'kbToggleGroup': ('Windows', 'Toggle Group'),\n" +
            "    'kbUngroup': ('Windows', 'Remove from Group'),\n" +
            "    'kbWindowGroupCycleNext': ('Windows', 'Next in Group'),\n" +
            "    'kbWindowGroupCyclePrev': ('Windows', 'Previous in Group'),\n" +
            "    'kbGoToWs': ('Workspaces', 'Switch Workspace (+ 1..0)'),\n" +
            "    'kbMoveWinToWs': ('Workspaces', 'Move Window to Workspace (+ 1..0)'),\n" +
            "    'kbNextWs': ('Workspaces', 'Next Workspace'),\n" +
            "    'kbPrevWs': ('Workspaces', 'Previous Workspace'),\n" +
            "    'kbSpecialWs': ('Workspaces', 'Special Workspace'),\n" +
            "    'kbMoveWinToWsSpecial': ('Workspaces', 'Move to Special Workspace'),\n" +
            "    'kbSystemMonitorWs': ('Workspaces', 'System Monitor'),\n" +
            "    'kbCommunicationWs': ('Workspaces', 'Communication Workspace'),\n" +
            "    'kbLock': ('System', 'Lock Screen'),\n" +
            "    'kbScreenshotRegion': ('Screenshots', 'Region Screenshot'),\n" +
            "    'kbScreenshotMonitor': ('Screenshots', 'Monitor Screenshot'),\n" +
            "    'kbScreenshotWindow': ('Screenshots', 'Window Screenshot'),\n" +
            "}\n" +
            "ipc_labels = {\n" +
            "    'open launcher': 'App Launcher',\n" +
            "    'open notifications': 'Notifications Center',\n" +
            "    'dnd': 'Toggle Do Not Disturb (DND)',\n" +
            "    'open wallpaper': 'Wallpaper Picker',\n" +
            "    'open clipboard': 'Clipboard History',\n" +
            "    'toggle': 'Toggle Island Dashboard',\n" +
            "    'open power': 'Power Menu',\n" +
            "    'open media': 'Media Player',\n" +
            "    'open calendar': 'Calendar',\n" +
            "    'open recorder': 'Screen Recorder Panel',\n" +
            "    'record': 'Start / Stop Recording',\n" +
            "    'settingsApp': 'System Settings',\n" +
            "    'toggleMic': 'Toggle Microphone',\n" +
            "}\n" +
            "if os.path.exists(kp):\n" +
            "    for idx, line in enumerate(open(kp, encoding='utf-8').readlines(), 1):\n" +
            "        m_ipc = re.match(r'^\\s*hl\\.bind\\(\\s*\"([^\"]+)\"\\s*,\\s*hl\\.dsp\\.exec_cmd\\(\\s*island_ipc\\s*\\.\\.\\s*\"([^\"]+)\"\\s*\\)', line)\n" +
            "        if m_ipc:\n" +
            "            keys, cmd = m_ipc.group(1), m_ipc.group(2)\n" +
            "            out.append({'category': 'Island', 'label': ipc_labels.get(cmd, cmd), 'keys': keys, 'cmd': cmd, 'source': 'keybinds', 'lineNo': idx, 'isIpc': True, 'varKey': '', 'editable': True})\n" +
            "            continue\n" +
            "        m_cmd = re.match(r'^\\s*hl\\.bind\\(\\s*\"([^\"]+)\"\\s*,\\s*hl\\.dsp\\.exec_cmd\\(\\s*\"([^\"]+)\"\\s*\\)', line)\n" +
            "        if m_cmd:\n" +
            "            keys, cmd = m_cmd.group(1), m_cmd.group(2)\n" +
            "            out.append({'category': 'Custom', 'label': cmd, 'keys': keys, 'cmd': cmd, 'source': 'keybinds', 'lineNo': idx, 'isIpc': False, 'varKey': '', 'editable': True})\n" +
            "if os.path.exists(vp):\n" +
            "    vtxt = open(vp, encoding='utf-8').read()\n" +
            "    for k, (cat, lbl) in var_labels.items():\n" +
            "        m = re.search(r'^\\s*' + k + r'\\s*=\\s*\"([^\"]*)\"', vtxt, re.M)\n" +
            "        if m and m.group(1):\n" +
            "            out.append({'category': cat, 'label': lbl, 'keys': m.group(1), 'cmd': '', 'source': 'vars', 'lineNo': 0, 'isIpc': False, 'varKey': k, 'editable': True})\n" +
            "print(json.dumps(out, ensure_ascii=False))",
            root.hyprDir
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    const arr = JSON.parse(text);
                    if (Array.isArray(arr)) root.binds = arr;
                } catch (e) {}
            }
        }
    }

    Process {
        id: optsProc
        command: [
            "sh", "-c",
            "for o in " +
            "general:layout general:gaps_in general:gaps_out general:gaps_workspaces general:border_size general:allow_tearing " +
            "scrolling:column_width scrolling:follow_focus scrolling:fullscreen_on_one_column " +
            "dwindle:preserve_split dwindle:smart_split dwindle:smart_resizing " +
            "decoration:rounding decoration:active_opacity decoration:inactive_opacity " +
            "decoration:blur:enabled decoration:blur:size decoration:blur:passes decoration:blur:xray decoration:blur:popups decoration:blur:special decoration:blur:input_methods " +
            "decoration:shadow:enabled decoration:shadow:range decoration:shadow:render_power " +
            "animations:enabled misc:animate_manual_resizes misc:animate_mouse_windowdragging " +
            "misc:vrr render:direct_scanout cursor:no_hardware_cursors misc:mouse_move_enables_dpms misc:key_press_enables_dpms " +
            "input:kb_layout input:kb_options input:repeat_delay input:repeat_rate input:numlock_by_default " +
            "input:follow_mouse input:sensitivity input:accel_profile input:natural_scroll " +
            "input:touchpad:natural_scroll input:touchpad:disable_while_typing; do " +
            "  hyprctl getoption \"$o\" -j 2>/dev/null; " +
            "done"
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                root.loading = false;
                const lines = text.trim().split("\n");
                for (let i = 0; i < lines.length; i++) {
                    const line = lines[i].trim();
                    if (!line.startsWith("{")) continue;
                    try {
                        const obj = JSON.parse(line);
                        root._applyParsedOption(obj);
                    } catch (e) {}
                }
            }
        }
    }

    function _parseOptVal(obj) {
        if (obj.bool !== undefined) return !!obj.bool;
        if (obj.int !== undefined) return obj.int;
        if (obj.float !== undefined) return obj.float;
        if (obj.str !== undefined) return obj.str === "[[EMPTY]]" ? "" : obj.str;
        if (obj.css !== undefined) {
            const first = String(obj.css).trim().split(/\s+/)[0];
            const n = parseInt(first, 10);
            return isNaN(n) ? 0 : n;
        }
        return undefined;
    }

    function _applyParsedOption(obj) {
        const k = obj.option;
        const v = _parseOptVal(obj);
        if (v === undefined) return;
        if (k === "general:layout") layout = String(v);
        else if (k === "general:gaps_in") gapsIn = Number(v);
        else if (k === "general:gaps_out") gapsOut = Number(v);
        else if (k === "general:gaps_workspaces") gapsWorkspaces = Number(v);
        else if (k === "general:border_size") borderSize = Number(v);
        else if (k === "general:allow_tearing") allowTearing = !!v;
        else if (k === "scrolling:column_width") scrollingColumnWidth = Number(v);
        else if (k === "scrolling:follow_focus") scrollingFollowFocus = !!v;
        else if (k === "scrolling:fullscreen_on_one_column") scrollingFullscreenOneCol = !!v;
        else if (k === "dwindle:preserve_split") dwindlePreserveSplit = !!v;
        else if (k === "dwindle:smart_split") dwindleSmartSplit = !!v;
        else if (k === "dwindle:smart_resizing") dwindleSmartResizing = !!v;
        else if (k === "decoration:rounding") rounding = Number(v);
        else if (k === "decoration:active_opacity") activeOpacity = Number(v);
        else if (k === "decoration:inactive_opacity") inactiveOpacity = Number(v);
        else if (k === "decoration:blur:enabled") blurEnabled = !!v;
        else if (k === "decoration:blur:size") blurSize = Number(v);
        else if (k === "decoration:blur:passes") blurPasses = Number(v);
        else if (k === "decoration:blur:xray") blurXray = !!v;
        else if (k === "decoration:blur:popups") blurPopups = !!v;
        else if (k === "decoration:blur:special") blurSpecial = !!v;
        else if (k === "decoration:blur:input_methods") blurInputMethods = !!v;
        else if (k === "decoration:shadow:enabled") shadowEnabled = !!v;
        else if (k === "decoration:shadow:range") shadowRange = Number(v);
        else if (k === "decoration:shadow:render_power") shadowRenderPower = Number(v);
        else if (k === "animations:enabled") animationsEnabled = !!v;
        else if (k === "misc:animate_manual_resizes") animateManualResizes = !!v;
        else if (k === "misc:animate_mouse_windowdragging") animateMouseDragging = !!v;
        else if (k === "misc:vrr") vrr = Number(v);
        else if (k === "render:direct_scanout") directScanout = Number(v);
        else if (k === "cursor:no_hardware_cursors") noHardwareCursors = !!v;
        else if (k === "misc:mouse_move_enables_dpms") mouseMoveDpms = !!v;
        else if (k === "misc:key_press_enables_dpms") keyPressDpms = !!v;
        else if (k === "input:kb_layout") kbLayout = String(v);
        else if (k === "input:kb_options") kbOptions = String(v);
        else if (k === "input:repeat_delay") repeatDelay = Number(v);
        else if (k === "input:repeat_rate") repeatRate = Number(v);
        else if (k === "input:numlock_by_default") numlockByDefault = !!v;
        else if (k === "input:follow_mouse") followMouse = Number(v);
        else if (k === "input:sensitivity") mouseSensitivity = Number(v);
        else if (k === "input:accel_profile") accelProfile = String(v) || "adaptive";
        else if (k === "input:natural_scroll") naturalScroll = !!v;
        else if (k === "input:touchpad:natural_scroll") touchpadNaturalScroll = !!v;
        else if (k === "input:touchpad:disable_while_typing") touchpadDisableTyping = !!v;
    }

    Process {
        id: varsReadProc
        command: [
            "python3", "-c",
            "import re, json, os, sys\n" +
            "p = os.path.join(sys.argv[1], 'variables.lua')\n" +
            "res = {}\n" +
            "if os.path.exists(p):\n" +
            "    txt = open(p, encoding='utf-8').read()\n" +
            "    for k in ['terminal','browser','editor','fileExplorer','audioSettings','cursorTheme','cursorSize','volumeStep','volumeMax']:\n" +
            "        m = re.search(r'^\\s*' + k + r'\\s*=\\s*\"([^\"]*)\"', txt, re.M)\n" +
            "        if m: res[k] = m.group(1)\n" +
            "        else:\n" +
            "            m2 = re.search(r'^\\s*' + k + r'\\s*=\\s*([0-9.]+)', txt, re.M)\n" +
            "            if m2: res[k] = float(m2.group(1)) if '.' in m2.group(1) else int(m2.group(1))\n" +
            "print(json.dumps(res))",
            root.hyprDir
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                try {
                    const obj = JSON.parse(text);
                    if (obj.terminal) root.appTerminal = obj.terminal;
                    if (obj.browser) root.appBrowser = obj.browser;
                    if (obj.editor) root.appEditor = obj.editor;
                    if (obj.fileExplorer) root.appFileExplorer = obj.fileExplorer;
                    if (obj.audioSettings) root.appAudioSettings = obj.audioSettings;
                    if (obj.cursorTheme) root.cursorTheme = obj.cursorTheme;
                    if (obj.cursorSize) root.cursorSize = Number(obj.cursorSize);
                    if (obj.volumeStep) root.volumeStep = Number(obj.volumeStep);
                    if (obj.volumeMax) root.volumeMax = Number(obj.volumeMax);
                } catch (e) {}
            }
        }
    }

    function resetHyprOverrides() {
        _overrides = ({});
        _monitorOverrides = ({});
        saveProfile();
        Quickshell.execDetached(["hyprctl", "reload"]);
        refreshTimer.restart();
    }

    Timer {
        id: refreshTimer
        interval: 400
        repeat: false
        onTriggered: root.refreshAll()
    }

    Connections {
        target: Hyprland
        function onRawEvent(ev) {
            if (ev.name === "configreloaded") {
                if (Object.keys(root._overrides).length > 0) {
                    applyAllOverrides();
                }
                refreshTimer.restart();
            }
        }
    }
}
