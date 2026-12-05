import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import Quickshell.Services.Pipewire
import Quickshell.Widgets
import qs.services
import qs.components

// Standalone System & Hyprland Settings application window.
// Minimal monochrome black & white aesthetic inspired by modern macOS/Wayland settings.
FloatingWindow {
 id: win
 title: "System & Hyprland Settings"
 implicitWidth: Theme.px(920)
 implicitHeight: Theme.px(640)
 minimumSize: Qt.size(Theme.px(740), Theme.px(500))
 color: "#050506"
 visible: HyprConf.windowOpen

 onClosed: HyprConf.closeWindow()

 // ── Monochrome Palette Tokens ──
 readonly property color bgMain: "#050506"
 readonly property color bgSidebar: "#09090B"
 readonly property color bgCard: "#0E0E11"
 readonly property color bgControl: "#18181C"
 readonly property color bgControlHover: "#222227"
 readonly property color bgSelectedRow: "#1E1E22"
 readonly property color borderSubtle: Qt.rgba(1, 1, 1, 0.06)
 readonly property color borderControl: Qt.rgba(1, 1, 1, 0.08)
 readonly property color dividerColor: Qt.rgba(1, 1, 1, 0.055)
 readonly property color textPrimary: "#F2F2F5"
 readonly property color textSecondary: "#9A9AA2"
 readonly property color textMuted: "#63636B"
 readonly property color accentWhite: Theme.controlFill
 readonly property color accentFillSoft: "#38383E"
 readonly property color textOnWhite: Theme.textOnAccent

 // ── Local State & Navigation History ──
 property string searchQuery: ""
 property string activeCat: HyprConf.activeCategory
 property var navHistory: [HyprConf.activeCategory]
 property int navIndex: 0
 property var allFonts: []
 property string fontSearch: ""
 property bool fontPickerExpanded: false
 property string bindSearch: ""
 property string bindCatFilter: "All"
 property bool showAddBind: false
 property string newBindKeys: ""
 property string newBindCmd: ""
 property int selectedMonitorIdx: 0

 Connections {
  target: HyprConf
  function onMonitorsChanged() {
   if (HyprConf.monitors && win.selectedMonitorIdx >= HyprConf.monitors.length) {
    win.selectedMonitorIdx = Math.max(0, HyprConf.monitors.length - 1);
   }
  }
 }

 // Selected monitor HDR & display draft state
 readonly property var selectedMon: (HyprConf.monitors && HyprConf.monitors.length > selectedMonitorIdx)
 ? HyprConf.monitors[selectedMonitorIdx] : null
 readonly property bool monHasHdr: !!(selectedMon && selectedMon.hardwareDetails && selectedMon.hardwareDetails.hdr)
 readonly property bool monHasVrr: !!(selectedMon && selectedMon.hardwareDetails && selectedMon.hardwareDetails.vrrCapable)

 property string hdrCm: "srgb"
 property int hdrBitdepth: 8
 property int hdrVrr: 0
 property real hdrSdrBrightness: 1.0
 property real hdrSdrSaturation: 1.0
 property real hdrSdrMinLum: 0.0
 property int hdrSdrMaxLum: 400
 property bool hdrOverrideEdidLum: false
 property real hdrMinLum: 0.0
 property int hdrMaxLum: 400
 property int hdrMaxAvgLum: 400
 property var _pendingMonCfg: null

 function syncMonitorDraft(idxOverride) {
 const idx = (idxOverride !== undefined) ? idxOverride : selectedMonitorIdx;
 const m = (HyprConf.monitors && HyprConf.monitors.length > idx) ? HyprConf.monitors[idx] : null;
 if (!m) return;
 const luaCfg = (HyprConf.guiLuaMonitors && HyprConf.guiLuaMonitors[m.name]) || ({});
 const ov = (HyprConf._monitorOverrides && HyprConf._monitorOverrides[m.name]) || ({});
 const hasHdr = !!(m.hardwareDetails && m.hardwareDetails.hdr);
 const hasVrr = !!(m.hardwareDetails && m.hardwareDetails.vrrCapable);

 hdrCm = m.colorManagementPreset || ov.cm || luaCfg.cm || "srgb";
 hdrBitdepth = (m.currentFormat && m.currentFormat.indexOf("10") !== -1)
 ? 10 : (ov.bitdepth !== undefined ? ov.bitdepth : (luaCfg.bitdepth !== undefined ? luaCfg.bitdepth : 8));
 if (!hasHdr) {
 hdrCm = "srgb";
 hdrBitdepth = 8;
 }
 if (hasVrr) {
 hdrVrr = ov.vrr !== undefined ? ov.vrr : (luaCfg.vrr !== undefined ? luaCfg.vrr : (m.vrr ? 2 : 0));
 } else {
 hdrVrr = 0;
 }
 hdrSdrBrightness = m.sdrBrightness !== undefined ? Number(m.sdrBrightness)
 : (ov.sdrbrightness !== undefined ? ov.sdrbrightness : (luaCfg.sdrbrightness !== undefined ? luaCfg.sdrbrightness : 1.0));
 hdrSdrSaturation = m.sdrSaturation !== undefined ? Number(m.sdrSaturation)
 : (ov.sdrsaturation !== undefined ? ov.sdrsaturation : (luaCfg.sdrsaturation !== undefined ? luaCfg.sdrsaturation : 1.0));
 hdrSdrMinLum = m.sdrMinLuminance !== undefined ? Number(m.sdrMinLuminance)
 : (ov.sdr_min_luminance !== undefined ? ov.sdr_min_luminance : (luaCfg.sdr_min_luminance !== undefined ? luaCfg.sdr_min_luminance : 0.0));
 hdrSdrMaxLum = m.sdrMaxLuminance !== undefined ? Math.round(Number(m.sdrMaxLuminance))
 : (ov.sdr_max_luminance !== undefined ? ov.sdr_max_luminance : (luaCfg.sdr_max_luminance !== undefined ? luaCfg.sdr_max_luminance : 400));
 const hasCustomEdidLum = (ov.min_luminance !== undefined || ov.max_luminance !== undefined || ov.max_avg_luminance !== undefined
 || luaCfg.min_luminance !== undefined || luaCfg.max_luminance !== undefined || luaCfg.max_avg_luminance !== undefined);
 hdrOverrideEdidLum = hasCustomEdidLum;
 hdrMinLum = ov.min_luminance !== undefined ? Number(ov.min_luminance)
 : (luaCfg.min_luminance !== undefined ? Number(luaCfg.min_luminance) : 0.0);
 hdrMaxLum = ov.max_luminance !== undefined ? Math.round(Number(ov.max_luminance))
 : (luaCfg.max_luminance !== undefined ? Math.round(Number(luaCfg.max_luminance)) : Math.max(400, hdrSdrMaxLum));
 hdrMaxAvgLum = ov.max_avg_luminance !== undefined ? Math.round(Number(ov.max_avg_luminance))
 : (luaCfg.max_avg_luminance !== undefined ? Math.round(Number(luaCfg.max_avg_luminance)) : hdrMaxLum);
 }

 function commitMonitor(patch, immediate) {
 const m = (HyprConf.monitors && HyprConf.monitors.length > selectedMonitorIdx)
 ? HyprConf.monitors[selectedMonitorIdx] : null;
 if (!m) return;
 const base = {
 name: m.name,
 disabled: m.disabled,
 mode: m.width + "x" + m.height + "@" + Number(m.refreshRate).toFixed(2) + "Hz",
 position: m.x + "x" + m.y,
 scale: m.scale,
 transform: m.transform || 0
 };
 if (monHasVrr) base.vrr = hdrVrr;
 if (monHasHdr) {
 base.bitdepth = hdrBitdepth;
 base.cm = hdrCm;
 if (hdrCm === "hdr" || hdrCm === "hdredid") {
 base.sdrbrightness = hdrSdrBrightness;
 base.sdrsaturation = hdrSdrSaturation;
 base.sdr_min_luminance = hdrSdrMinLum;
 base.sdr_max_luminance = hdrSdrMaxLum;
 if (hdrOverrideEdidLum) {
 base.min_luminance = hdrMinLum;
 base.max_luminance = hdrMaxLum;
 base.max_avg_luminance = hdrMaxAvgLum;
 }
 }
 }
 if (patch) {
 for (const k in patch) base[k] = patch[k];
 }
 _pendingMonCfg = base;
 if (immediate) {
 monApplyTimer.stop();
 HyprConf.applyMonitor(base);
 } else {
 if (!monApplyTimer.running) monApplyTimer.start();
 }
 }

 Timer {
 id: monApplyTimer
 interval: 75
 repeat: false
 onTriggered: {
 if (win._pendingMonCfg) HyprConf.applyMonitor(win._pendingMonCfg);
 }
 }

 onSelectedMonitorIdxChanged: syncMonitorDraft(selectedMonitorIdx)
 onSelectedMonChanged: if (!monApplyTimer.running) syncMonitorDraft(selectedMonitorIdx)

 readonly property bool canGoBack: navIndex > 0
 readonly property bool canGoForward: navIndex < navHistory.length - 1

 function navigateTo(catId, recordHistory) {
 if (!catId || catId === activeCat) return;
 activeCat = catId;
 HyprConf.activeCategory = catId;
 contentFlick.contentY = 0;
 if (recordHistory !== false) {
 const next = navHistory.slice(0, navIndex + 1);
 next.push(catId);
 navHistory = next;
 navIndex = next.length - 1;
 }
 }

 function goBack() {
 if (!canGoBack) return;
 navIndex--;
 navigateTo(navHistory[navIndex], false);
 }

 function goForward() {
 if (!canGoForward) return;
 navIndex++;
 navigateTo(navHistory[navIndex], false);
 }

 function openSearchResult(cat, act) {
 if (cat) navigateTo(cat, true);
 if (act === "fontModal") {
 fontSearch = "";
 fontPickerExpanded = true;
 }
 Qt.callLater(function() {
 searchBox.text = "";
 win.searchQuery = "";
 });
 }

 readonly property var categories: [
 { id: "island", name: "Island & Notch", icon: "dock_to_bottom", kw: "island notch widget clock osd live activity duo" },
 { id: "appearance", name: "Appearance & Wallpaper", icon: "palette", kw: "theme scale font accent color wallpaper cursor " },
 { id: "monitors", name: "Displays & Monitors", icon: "monitor", kw: "monitor display resolution hz refresh vrr hdr sdr luminance bitdepth night light brightness " },
 { id: "hypr_windows", name: "Windows & Layout", icon: "view_quilt", kw: "hyprland layout scrolling dwindle master gaps border tearing " },
 { id: "hypr_decor", name: "Decoration & Effects", icon: "blur_on", kw: "hyprland rounding opacity blur shadow " },
 { id: "hypr_anim", name: "Animations & Render", icon: "animation", kw: "hyprland animations speed game mode vrr scanout dpms " },
 { id: "input", name: "Input & Devices", icon: "keyboard", kw: "keyboard layout repeat mouse sensitivity accel touchpad scroll " },
 { id: "keybinds_apps", name: "Apps & Keybinds", icon: "terminal", kw: "apps terminal browser editor keybinds shortcuts hotkeys " },
 { id: "audio_media", name: "Audio & Recording", icon: "volume_up", kw: "audio mixer volume mic sink recorder fps bitrate codec " },
 { id: "system", name: "About System", icon: "settings", kw: "system cpu ram disk ip uptime reload reset " }
 ]

 readonly property var allSearchableSettings: [
 // Island & Notch
 { label: "Compact Notch Indicator", sub: "Weather / CPU / LAN / Hide", cat: "island", catName: "Island & Notch", icon: "dock_to_bottom", kw: " cpu compact widget" },
 { label: "Clock Seconds (HH:MM:SS)", sub: "Show seconds in compact notch", cat: "island", catName: "Island & Notch", icon: "schedule", kw: " clock seconds" },
 { label: "Auto-Collapse Island", sub: "Collapse when cursor leaves", cat: "island", catName: "Island & Notch", icon: "unfold_less", kw: " auto collapse" },
 { label: "Hide Notch in Fullscreen / Games", sub: "Auto-hide in games and fullscreen", cat: "island", catName: "Island & Notch", icon: "sports_esports", kw: " fullscreen hide games" },
 { label: "Volume & Layout OSD", sub: "On-screen display popups", cat: "island", catName: "Island & Notch", icon: "notifications", kw: "osd " },
 { label: "Live Activity (Wings)", sub: "Wings style, media, mic, clipboard (Duo deferred)", cat: "island", catName: "Island & Notch", icon: "hdr_strong", kw: "live activity duo glow" },
 // Appearance & Wallpaper
 { label: "System & UI Font", sub: "Choose font with live preview", cat: "appearance", catName: "Appearance & Wallpaper", icon: "font_download", action: "fontModal", kw: " font family typeface" },
 { label: "Font Size", sub: "Global font size (10–18 px)", cat: "appearance", catName: "Appearance & Wallpaper", icon: "format_size", action: "fontModal", kw: " font size px" },
 { label: "Interface Scale (UI Scale)", sub: "Scale island and settings UI", cat: "appearance", catName: "Appearance & Wallpaper", icon: "aspect_ratio", kw: " ui scale" },
 { label: "Accent ", sub: "Active UI accent color", cat: "appearance", catName: "Appearance & Wallpaper", icon: "palette", kw: " accent color" },
 { label: "Desktop Wallpaper", sub: "Pick image, folder, or random wallpaper", cat: "appearance", catName: "Appearance & Wallpaper", icon: "wallpaper", kw: " wallpaper background" },
 { label: "Cursor Size", sub: "Mouse cursor size and theme", cat: "appearance", catName: "Appearance & Wallpaper", icon: "mouse", kw: " cursor size theme" },
 // Displays & Monitors
 { label: "Display Brightness", sub: "Adjust display brightness", cat: "monitors", catName: "Displays & Monitors", icon: "brightness_6", kw: " brightness " },
 { label: "Night Light", sub: "Warm filter and color temperature", cat: "monitors", catName: "Displays & Monitors", icon: "bedtime", kw: " hyprsunset night light" },
 { label: "Resolution & Refresh Rate", sub: "Choose display mode and scale", cat: "monitors", catName: "Displays & Monitors", icon: "monitor", kw: " hz scale" },
 { label: "Adaptive Sync (VRR)", sub: "Off / Always / Fullscreen", cat: "monitors", catName: "Displays & Monitors", icon: "sync", kw: "vrr freesync gsync " },
 { label: "HDR, Bit Depth & SDR/HDR Luminance", sub: "sRGB, HDR EDID, 8/10-bit, sdrbrightness, sdrsaturation, luminance", cat: "monitors", catName: "Displays & Monitors", icon: "hdr_on", kw: "hdr sdr bitdepth 10bit luminance sdrbrightness sdrsaturation" },
 // Windows & Layout
 { label: "Window Layout Algorithm", sub: "scrolling / dwindle / master", cat: "hypr_windows", catName: "Windows & Layout", icon: "view_quilt", kw: " layout scrolling dwindle master" },
 { label: "Inner & Outer Gaps", sub: "gaps_in, gaps_out, gaps_workspaces", cat: "hypr_windows", catName: "Windows & Layout", icon: "padding", kw: " gaps_in gaps_out gaps_workspaces" },
 { label: "Window Border Size (border_size)", sub: "Window border width in pixels", cat: "hypr_windows", catName: "Windows & Layout", icon: "border_style", kw: " border_size" },
 { label: "Allow Tearing (allow_tearing)", sub: "Lower input latency in games", cat: "hypr_windows", catName: "Windows & Layout", icon: "bolt", kw: "tearing " },
 // Decoration & Effects
 { label: "Window Corner Rounding (rounding)", sub: "Hyprland window corner radius", cat: "hypr_decor", catName: "Decoration & Effects", icon: "rounded_corner", kw: " rounding radius" },
 { label: "Window Opacity", sub: "Active and inactive window opacity", cat: "hypr_decor", catName: "Decoration & Effects", icon: "opacity", kw: " opacity active inactive" },
 { label: "Blur", sub: "Enable, size, passes, X-Ray, popups", cat: "hypr_decor", catName: "Decoration & Effects", icon: "blur_on", kw: " blur size passes xray" },
 { label: "Window Shadows", sub: "Enable, range, and softness", cat: "hypr_decor", catName: "Decoration & Effects", icon: "shadow", kw: " shadow range render_power" },
 // Animations & Render
 { label: "Game Mode", sub: "Disables animations, blur, and gaps", cat: "hypr_anim", catName: "Animations & Render", icon: "sports_esports", kw: " game mode " },
 { label: "Hyprland Animations", sub: "Master toggle and resize animations", cat: "hypr_anim", catName: "Animations & Render", icon: "animation", kw: " animations resize" },
 { label: "Direct Scanout & DPMS", sub: "Compositor bypass, hardware cursors, DPMS", cat: "hypr_anim", catName: "Animations & Render", icon: "memory", kw: "direct scanout dpms hardware cursors" },
 // Input & Devices
 { label: "Keyboard Layouts (kb_layout)", sub: "Select keyboard layouts (us, ru, etc.)", cat: "input", catName: "Input & Devices", icon: "language", kw: " kb_layout us ru" },
 { label: "Layout Switch Keybind", sub: "Alt+Shift, Ctrl+Shift, Win+Space, Caps Lock", cat: "input", catName: "Input & Devices", icon: "keyboard", kw: " kb_options alt shift" },
 { label: "Key Repeat Delay & Rate", sub: "repeat_delay, repeat_rate, NumLock", cat: "input", catName: "Input & Devices", icon: "speed", kw: " repeat_delay repeat_rate numlock" },
 { label: "Mouse Sensitivity & Acceleration", sub: "sensitivity, Adaptive / Flat, Natural Scroll", cat: "input", catName: "Input & Devices", icon: "mouse", kw: " flat adaptive scroll " },
 // Apps & Keybinds
 { label: "Default Applications", sub: "Terminal, browser, editor, files, mixer", cat: "keybinds_apps", catName: "Apps & Keybinds", icon: "apps", kw: " terminal browser" },
 { label: "Keybinds & Shortcuts", sub: "Add, edit, and remove Hyprland keybinds", cat: "keybinds_apps", catName: "Apps & Keybinds", icon: "keyboard_command_key", kw: " keybinds shortcuts" },
 // Audio & Recording
 { label: "Volume, Output Sink & Microphone", sub: "Switch devices, mute, microphone", cat: "audio_media", catName: "Audio & Recording", icon: "volume_up", kw: " audio volume mic mute" },
 { label: "Screen Recording (gpu-screen-recorder)", sub: "FPS, codec, countdown, desktop & mic audio", cat: "audio_media", catName: "Audio & Recording", icon: "videocam", kw: " recorder fps codec" },
 // About System
 { label: "System Info & Reset", sub: "Hyprland version, CPU/RAM, reset profiles", cat: "system", catName: "About System", icon: "info", kw: " reset cpu ram uptime" }
 ]

 readonly property var searchResults: {
 const q = searchQuery.trim().toLowerCase();
 if (!q) return [];
 return allSearchableSettings.filter(item =>
 item.label.toLowerCase().indexOf(q) !== -1 ||
 item.sub.toLowerCase().indexOf(q) !== -1 ||
 item.catName.toLowerCase().indexOf(q) !== -1 ||
 item.kw.toLowerCase().indexOf(q) !== -1
 );
 }

 readonly property var filteredCategories: {
 const q = searchQuery.trim().toLowerCase();
 if (!q) return categories;
 return categories.filter(c =>
 c.name.toLowerCase().indexOf(q) !== -1 ||
 c.kw.toLowerCase().indexOf(q) !== -1 ||
 c.id.toLowerCase().indexOf(q) !== -1
 );
 }

 Connections {
 target: HyprConf
 function onActiveCategoryChanged() {
 if (win.activeCat !== HyprConf.activeCategory) {
 win.navigateTo(HyprConf.activeCategory, true);
 }
 }
 function onWindowOpenChanged() {
 if (HyprConf.windowOpen) {
 HyprConf.refreshAll();
 contentFlick.contentY = 0;
 }
 }
 function onMonitorsChanged() {
 win.syncMonitorDraft(win.selectedMonitorIdx);
 }
 function onGuiLuaMonitorsChanged() {
 win.syncMonitorDraft(win.selectedMonitorIdx);
 }
 }

 Component.onCompleted: {
 Brightness.ensureInit();
 HyprConf.refreshAll();
 syncMonitorDraft(selectedMonitorIdx);
 }

 onFontPickerExpandedChanged: {
 if (fontPickerExpanded && allFonts.length === 0) initFonts();
 }

 function initFonts() {
 const raw = Qt.fontFamilies();
 const map = {};
 const list = [];
 const popular = [
 "SF Pro Rounded", "SF Pro Display", "SF Compact Text", "Inter", "Roboto",
 "Cantarell", "Adwaita Sans", "Ubuntu", "DejaVu Sans",
 "JetBrains Mono", "Fira Code", "Noto Sans"
 ];
 for (let i = 0; i < popular.length; i++) {
 if (raw.indexOf(popular[i]) !== -1) {
 map[popular[i]] = true;
 list.push(popular[i]);
 }
 }
 const rest = [];
 for (let i = 0; i < raw.length; i++) {
 const f = raw[i];
 if (!map[f] && f.indexOf("@") === -1 && f.indexOf(".") === -1) {
 map[f] = true;
 rest.push(f);
 }
 }
 rest.sort();
 allFonts = list.concat(rest);
 }

 // ── Reusable Reference-Style Monochrome Components ──

 // Group label outside above the card + rounded container
 component SettingsGroup: Column {
 default property alias content: cardCol.data
 property string title: ""
 width: parent ? parent.width : Theme.px(560)
 spacing: Theme.px(7)

 Text {
 visible: title.length > 0
 text: title
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 font.weight: Font.Medium
 leftPadding: Theme.px(4)
 }

 Rectangle {
 width: parent.width
 implicitHeight: cardCol.implicitHeight + Theme.px(4)
 radius: Theme.px(13)
 color: win.bgCard
 border.width: 1
 border.color: win.borderSubtle

 Column {
 id: cardCol
 anchors.left: parent.left
 anchors.right: parent.right
 anchors.top: parent.top
 anchors.topMargin: Theme.px(2)
 spacing: 0
 }
 }
 }

 component RowDivider: Rectangle {
 width: parent ? parent.width - Theme.px(28) : Theme.px(500)
 anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
 height: 1
 color: win.dividerColor
 }

 // Standard monochrome toggle row
 component ToggleRow: Item {
 property string label: ""
 property string sublabel: ""
 property bool checked: false
 signal toggled()

 width: parent ? parent.width : Theme.px(520)
 height: sublabel.length > 0 ? Theme.px(52) : Theme.px(44)

 Column {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.right: sw.left
 anchors.rightMargin: Theme.px(12)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(2)

 Text {
 text: label
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 font.weight: Font.Normal
 elide: Text.ElideRight
 width: parent.width
 }
 Text {
 visible: sublabel.length > 0
 text: sublabel
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(10)
 elide: Text.ElideRight
 width: parent.width
 }
 }

 Rectangle {
 id: sw
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(38); height: Theme.px(22); radius: height / 2
 color: checked ? win.accentWhite : "#242429"
 Behavior on color { ColorAnimation { duration: 150 } }

 Rectangle {
 width: Theme.px(16); height: width; radius: width / 2
 anchors.verticalCenter: parent.verticalCenter
 x: checked ? (parent.width - width - Theme.px(3)) : Theme.px(3)
 color: checked ? win.textOnWhite : "#8E8E96"
 Behavior on x { Spring { epsilon: 0.1 } }
 }

 MouseArea {
 anchors.fill: parent
 cursorShape: Qt.PointingHandCursor
 onClicked: toggled()
 }
 }
 }

 // Reference-style stepped slider with dot ticks and crisp white thumb
 component SliderRow: Item {
 property string label: ""
 property string valueText: ""
 property real minVal: 0
 property real maxVal: 100
 property real stepSize: 1
 property real currentVal: 0
 property int tickCount: 9
 signal valueMoved(real v)

 readonly property real normVal: maxVal > minVal
 ? Math.max(0, Math.min(1, (currentVal - minVal) / (maxVal - minVal)))
 : 0
 property bool dragging: false
 property real dragNorm: 0
 property real _lastEmitted: NaN
 readonly property real visualNorm: dragging ? dragNorm : normVal

 width: parent ? parent.width : Theme.px(520)
 height: Theme.px(62)

 Item {
 anchors.left: parent.left
 anchors.right: parent.right
 anchors.leftMargin: Theme.px(14)
 anchors.rightMargin: Theme.px(14)
 anchors.top: parent.top
 anchors.topMargin: Theme.px(10)
 height: Theme.px(18)

 Text {
 anchors.left: parent.left
 anchors.verticalCenter: parent.verticalCenter
 text: label
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 font.weight: Font.Normal
 }

 Text {
 anchors.right: parent.right
 anchors.verticalCenter: parent.verticalCenter
 text: valueText
 color: win.textSecondary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(11)
 }
 }

 // Track with stepped dots + soft fill + white circular knob
 Item {
 id: trackArea
 anchors.left: parent.left
 anchors.right: parent.right
 anchors.leftMargin: Theme.px(14)
 anchors.rightMargin: Theme.px(14)
 anchors.bottom: parent.bottom
 anchors.bottomMargin: Theme.px(10)
 height: Theme.px(20)

 Rectangle {
 id: trackBg
 anchors.left: parent.left
 anchors.right: parent.right
 anchors.verticalCenter: parent.verticalCenter
 height: Theme.px(16)
 radius: height / 2
 color: "#151518"
 border.width: 1
 border.color: Qt.rgba(1, 1, 1, 0.04)

 // Soft filled pill
 Rectangle {
 anchors.left: parent.left
 anchors.top: parent.top
 anchors.bottom: parent.bottom
 width: Math.max(height, Math.round(parent.width * visualNorm))
 radius: height / 2
 color: win.accentFillSoft
 Behavior on width { enabled: !dragging; NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
 }

 // Subtle tick dots along track
 Repeater {
 model: tickCount
 Rectangle {
 required property int index
 width: Theme.px(2.5)
 height: Theme.px(2.5)
 radius: width / 2
 anchors.verticalCenter: parent.verticalCenter
 x: {
 const pad = Theme.px(10);
 const usable = Math.max(1, trackBg.width - pad * 2);
 const frac = tickCount > 1 ? (index / (tickCount - 1)) : 0.5;
 return Math.round(pad + usable * frac - width / 2);
 }
 color: Qt.rgba(1, 1, 1, 0.25)
 }
 }

 // Crisp white thumb handle
 Rectangle {
 width: Theme.px(12)
 height: Theme.px(12)
 radius: width / 2
 anchors.verticalCenter: parent.verticalCenter
 x: Math.max(Theme.px(2), Math.min(parent.width - width - Theme.px(2),
 Math.round(parent.width * visualNorm - width / 2)))
 color: win.accentWhite
 scale: dragging ? 1.12 : 1.0
 Behavior on x { enabled: !dragging; NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
 Behavior on scale { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
 }
 }

 MouseArea {
 anchors.fill: parent
 cursorShape: Qt.PointingHandCursor
 preventStealing: true
 function updateFromX(mx) {
 const frac = Math.max(0, Math.min(1, mx / Math.max(1, width)));
 dragNorm = frac;
 const raw = minVal + frac * (maxVal - minVal);
 const stepped = stepSize > 0 ? Math.round(raw / stepSize) * stepSize : raw;
 const clamped = Math.max(minVal, Math.min(maxVal, stepped));
 if (isNaN(_lastEmitted) || Math.abs(clamped - _lastEmitted) > 1e-6) {
 _lastEmitted = clamped;
 valueMoved(clamped);
 }
 }
 onPressed: m => {
 dragging = true;
 _lastEmitted = NaN;
 updateFromX(m.x);
 }
 onPositionChanged: m => { if (pressed) updateFromX(m.x); }
 onReleased: { dragging = false; }
 onCanceled: { dragging = false; }
 }
 }
 }

 // Action row like "Wallpaper ... Choose... →"
 component ActionRow: Item {
 property string label: ""
 property string actionText: ""
 signal triggered()

 width: parent ? parent.width : Theme.px(520)
 height: Theme.px(44)

 Rectangle {
 anchors.fill: parent
 radius: Theme.px(11)
 color: actMa.containsMouse ? Qt.rgba(1, 1, 1, 0.03) : Qt.transparent
 }

 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: label
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }

 Row {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(5)

 Text {
 anchors.verticalCenter: parent.verticalCenter
 text: actionText
 color: actMa.containsMouse ? win.textPrimary : win.textSecondary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 }
 Icon {
 anchors.verticalCenter: parent.verticalCenter
 name: "arrow_forward"
 size: Theme.px(13)
 color: actMa.containsMouse ? win.textPrimary : win.textMuted
 }
 }

 MouseArea {
 id: actMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: triggered()
 }
 }

 // Pill button for segmented selectors & actions
 component PillButton: Rectangle {
 property string label: ""
 property string iconName: ""
 property bool active: false
 signal clicked()

 height: Theme.px(30)
 radius: Theme.px(8)
 color: active ? win.accentWhite : (pillMa.containsMouse ? win.bgControlHover : win.bgControl)
 border.width: active ? 0 : 1
 border.color: win.borderControl

 Row {
 anchors.centerIn: parent
 spacing: Theme.px(5)
 Icon {
 visible: iconName.length > 0
 anchors.verticalCenter: parent.verticalCenter
 name: iconName
 size: Theme.px(13)
 color: active ? win.textOnWhite : win.textSecondary
 }
 Text {
 anchors.verticalCenter: parent.verticalCenter
 text: label
 color: active ? win.textOnWhite : win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 font.weight: active ? Font.DemiBold : Font.Normal
 }
 }
 MouseArea {
 id: pillMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: parent.clicked()
 }
 }

 // ── Main Window Layout ──
 RowLayout {
 anchors.fill: parent
 spacing: 0

 // ── Left Sidebar (Reference Style) ──
 Rectangle {
 Layout.fillHeight: true
 Layout.preferredWidth: Theme.px(230)
 color: win.bgSidebar

 ColumnLayout {
 anchors.fill: parent
 anchors.margins: Theme.px(12)
 spacing: Theme.px(10)

 // Top Search Input ("Search Settings")
 Rectangle {
 Layout.fillWidth: true
 height: Theme.px(32)
 radius: Theme.px(9)
 color: win.bgControl
 border.width: 1
 border.color: searchBox.activeFocus ? Qt.rgba(1, 1, 1, 0.22) : win.borderSubtle

 Row {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 spacing: Theme.px(7)

 Icon {
 anchors.verticalCenter: parent.verticalCenter
 name: "search"
 size: Theme.px(14)
 color: win.textMuted
 }

 TextInput {
 id: searchBox
 anchors.verticalCenter: parent.verticalCenter
 width: parent.width - Theme.px(24)
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 clip: true
 onTextChanged: win.searchQuery = text

 Text {
 visible: searchBox.text.length === 0
 text: "Search Settings"
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 }
 }
 }
 }

 // Category List with Circular Icon Badges
 ListView {
 Layout.fillWidth: true
 Layout.fillHeight: true
 clip: true
 spacing: Theme.px(4)
 model: win.filteredCategories

 delegate: Rectangle {
 id: catItem
 required property var modelData
 width: ListView.view.width
 height: Theme.px(38)
 radius: Theme.px(10)
 readonly property bool isSelected: win.activeCat === modelData.id
 color: isSelected ? win.bgSelectedRow : (catMa.containsMouse ? Qt.rgba(1, 1, 1, 0.04) : Qt.transparent)

 Row {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(7)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(10)

 // Circular icon badge (white circle when active, dark circle when inactive)
 Rectangle {
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(26)
 height: Theme.px(26)
 radius: width / 2
 color: catItem.isSelected ? win.accentWhite : "#1B1B1F"

 Icon {
 anchors.centerIn: parent
 name: catItem.modelData.icon
 size: Theme.px(14)
 color: catItem.isSelected ? win.textOnWhite : win.textSecondary
 }
 }

 Text {
 anchors.verticalCenter: parent.verticalCenter
 text: catItem.modelData.name
 color: catItem.isSelected ? win.textPrimary : "#C8C8D0"
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 font.weight: catItem.isSelected ? Font.Medium : Font.Normal
 }
 }

 MouseArea {
 id: catMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: win.openSearchResult(catItem.modelData.id, "")
 }
 }
 }

 // Minimal bottom actions
 Row {
 Layout.fillWidth: true
 spacing: Theme.px(6)

 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 height: Theme.px(28)
 label: "Reload Hypr"
 iconName: "refresh"
 onClicked: Quickshell.execDetached(["hyprctl", "reload"])
 }
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 height: Theme.px(28)
 label: "Close"
 iconName: "close"
 onClicked: HyprConf.closeWindow()
 }
 }
 }
 }

 // Subtle vertical divider
 Rectangle {
 Layout.fillHeight: true
 width: 1
 color: win.dividerColor
 }

 // ── Right Content Area ──
 ColumnLayout {
 Layout.fillWidth: true
 Layout.fillHeight: true
 spacing: 0

 // Top Navigation Bar (Back / Forward arrows like reference)
 Item {
 Layout.fillWidth: true
 Layout.preferredHeight: Theme.px(44)

 Row {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(16)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(6)

 Rectangle {
 width: Theme.px(26); height: Theme.px(26); radius: Theme.px(8)
 color: backMa.containsMouse && win.canGoBack ? win.bgControlHover : win.bgControl
 opacity: win.canGoBack ? 1.0 : 0.4
 Icon {
 anchors.centerIn: parent
 name: "arrow_back"
 size: Theme.px(14)
 color: win.textPrimary
 }
 MouseArea {
 id: backMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: win.canGoBack ? Qt.PointingHandCursor : Qt.ArrowCursor
 onClicked: win.goBack()
 }
 }

 Rectangle {
 width: Theme.px(26); height: Theme.px(26); radius: Theme.px(8)
 color: fwdMa.containsMouse && win.canGoForward ? win.bgControlHover : win.bgControl
 opacity: win.canGoForward ? 1.0 : 0.4
 Icon {
 anchors.centerIn: parent
 name: "arrow_forward"
 size: Theme.px(14)
 color: win.textPrimary
 }
 MouseArea {
 id: fwdMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: win.canGoForward ? Qt.PointingHandCursor : Qt.ArrowCursor
 onClicked: win.goForward()
 }
 }
 }

 // Current category title subtle right-aligned
 Text {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(18)
 anchors.verticalCenter: parent.verticalCenter
 text: {
 for (let i = 0; i < win.categories.length; i++) {
 if (win.categories[i].id === win.activeCat) return win.categories[i].name;
 }
 return "";
 }
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 font.weight: Font.Medium
 }
 }

 // Scrollable Settings Body
 Item {
 Layout.fillWidth: true
 Layout.fillHeight: true

 Flickable {
 id: contentFlick
 anchors.fill: parent
 anchors.leftMargin: Theme.px(16)
 anchors.rightMargin: Theme.px(16)
 anchors.bottomMargin: Theme.px(14)
 contentWidth: width
 contentHeight: pageCol.implicitHeight + Theme.px(24)
 clip: true
 boundsBehavior: Flickable.StopAtBounds

 Column {
 id: pageCol
 width: contentFlick.width
 spacing: Theme.px(16)

 // ═══════════════════════════════════════════════════════
 // 1. (island)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "island"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Compact Indicator"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 Repeater {
 model: [
 { id: "weather", name: "Weather", icon: "cloud" },
 { id: "cpu", name: "CPU / Temp", icon: "memory" },
 { id: "net", name: "LAN Net", icon: "swap_vert" },
 { id: "none", name: "Hide", icon: "visibility_off" }
 ]
 PillButton {
 required property var modelData
 width: (parent.width - Theme.px(18)) / 4
 label: modelData.name
 iconName: modelData.icon
 active: IslandPrefs.compactWidget === modelData.id
 onClicked: IslandPrefs.setCompactWidget(modelData.id)
 }
 }
 }
 }
 }

 SettingsGroup {
 title: "Behavior & OSD"
 ToggleRow {
 label: "Clock Seconds (HH:MM:SS)"
 checked: IslandPrefs.showSeconds
 onToggled: IslandPrefs.toggleSeconds()
 }
 RowDivider {}
 ToggleRow {
 label: "Auto-Collapse on Cursor Leave"
 checked: IslandPrefs.autoCollapse
 onToggled: IslandPrefs.toggleAutoCollapse()
 }
 RowDivider {}
 ToggleRow {
 label: "Hide Notch in Fullscreen / Games"
 checked: IslandPrefs.hideInGames
 onToggled: IslandPrefs.toggleHideInGames()
 }
 RowDivider {}
 ToggleRow {
 label: "Show OSD in Games"
 checked: IslandPrefs.showOsdInGames
 onToggled: IslandPrefs.toggleShowOsdInGames()
 }
 RowDivider {}
 ToggleRow {
 label: "Volume OSD"
 checked: IslandPrefs.showVolumeOsd
 onToggled: IslandPrefs.toggleVolumeOsd()
 }
 RowDivider {}
 ToggleRow {
 label: "Keyboard Layout OSD"
 checked: IslandPrefs.showLayoutOsd
 onToggled: IslandPrefs.toggleLayoutOsd()
 }
 }

 SettingsGroup {
 title: "Live Activity"
 ToggleRow {
 label: "Enable Live Activity"
 checked: IslandPrefs.liveWingsEnabled
 onToggled: IslandPrefs.togglePref("liveWingsEnabled")
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(48)
 enabled: IslandPrefs.liveWingsEnabled
 opacity: enabled ? 1.0 : 0.4
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Inside Notch (Inline)"
 iconName: "splitscreen_left"
 active: IslandPrefs.liveActivityStyle === "inline"
 onClicked: IslandPrefs.setLiveActivityStyle("inline")
 }
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Duo Bubble (deferred)"
 iconName: "hdr_strong"
 active: false
 enabled: false
 opacity: 0.45
 onClicked: {}
 }
 }
 }
 RowDivider {}
 Repeater {
 model: [
 { key: "liveMediaEnabled", name: "Media Art & Audio Wave" },
 { key: "liveMediaShowTitle", name: "Track Title in Wing" },
 { key: "liveRecorder", name: "Screen Recorder (Live Activity)" },
 { key: "liveClipboardPulse", name: "Clipboard OSD" },
 { key: "liveClipboardPreview", name: "Clipboard Preview" },
 { key: "liveMicPrivacy", name: "Mic Privacy Indicator" },
 { key: "liveThermalAlert", name: "Thermal / Load Alert" },
 { key: "liveSystemModes", name: "System Modes" },
 { key: "liveAudioMuted", name: "Muted Output Indicator" },
 { key: "liveCapsLock", name: "Caps Lock OSD" },
 { key: "liveTrackOsd", name: "Track Change OSD" },
 { key: "liveModeOsd", name: "System Mode OSD" },
 { key: "liveGamepadOsd", name: "Gamepad OSD" },
 { key: "liveUsbOsd", name: "USB Drive OSD" },
 { key: "liveCpuProfileOsd", name: "CPU Profile OSD" },
 { key: "liveAmbientGlow", name: "Ambient Rim Glow" }
 ]
 Column {
 required property var modelData
 required property int index
 width: parent.width
 enabled: IslandPrefs.liveWingsEnabled
 opacity: enabled ? 1.0 : 0.4
 RowDivider { visible: index > 0 }
 ToggleRow {
 label: modelData.name
 checked: !!IslandPrefs[modelData.key]
 onToggled: IslandPrefs.togglePref(modelData.key)
 }
 }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 2. (appearance)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "appearance"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 ActionRow {
 label: "Desktop Wallpaper"
 actionText: "Choose..."
 onTriggered: Wallpapers.pickFileDialog()
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(176)
 GridView {
 anchors.fill: parent
 anchors.margins: Theme.px(10)
 cellWidth: width / 4
 cellHeight: Theme.px(78)
 clip: true
 model: Wallpapers.walls.slice(0, 16)
 delegate: Item {
 required property string modelData
 width: GridView.view.cellWidth
 height: GridView.view.cellHeight
 Rectangle {
 anchors.fill: parent
 anchors.margins: Theme.px(3)
 radius: Theme.px(8)
 color: "#151518"
 border.width: Wallpapers.currentWall === modelData ? 2 : 0
 border.color: win.accentWhite
 clip: true
 Image {
 anchors.fill: parent
 source: win.activeCat === "appearance" ? Wallpapers.fileUrl(modelData) : ""
 fillMode: Image.PreserveAspectCrop
 asynchronous: true
 cache: false
 sourceSize: Qt.size(160, 96)
 }
 MouseArea {
 anchors.fill: parent
 cursorShape: Qt.PointingHandCursor
 onClicked: Wallpapers.apply(modelData)
 }
 }
 }
 }
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(46)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(8)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Wallpaper Folder"
 iconName: "folder_open"
 onClicked: Wallpapers.pickFolderDialog()
 }
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Random Wallpaper"
 iconName: "shuffle"
 onClicked: Wallpapers.pickRandom()
 }
 }
 }
 }

 SettingsGroup {
 title: "Accent"
 Item {
 width: parent.width
 height: Theme.px(48)
 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "Monochrome & Accent Tints"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Row {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(7)
 Repeater {
 model: ["#FFFFFF", "#D4D4DC", "#A1A1AA", "#5EEAD4", "#0A84FF", "#BF5AF2"]
 Rectangle {
 required property string modelData
 width: Theme.px(20); height: width; radius: width / 2
 color: modelData
 border.width: IslandPrefs.accentColor.toUpperCase() === modelData ? 2 : 1
 border.color: IslandPrefs.accentColor.toUpperCase() === modelData ? "#FFFFFF" : Qt.rgba(1, 1, 1, 0.2)
 scale: IslandPrefs.accentColor.toUpperCase() === modelData ? 1.15 : 1.0
 MouseArea {
 anchors.fill: parent
 cursorShape: Qt.PointingHandCursor
 onClicked: IslandPrefs.setAccentColor(modelData)
 }
 }
 }
 }
 }
 }

 SettingsGroup {
 title: "Typography & Scale (System & Island)"
 SliderRow {
 label: "Font Size"
 valueText: IslandPrefs.fontSize + " px"
 minVal: 10; maxVal: 18; stepSize: 1; tickCount: 9
 currentVal: IslandPrefs.fontSize
 onValueMoved: v => {
 const sz = Math.round(v);
 IslandPrefs.setFontSize(sz);
 HyprConf.applySystemFont(IslandPrefs.fontFamily, sz);
 }
 }
 RowDivider {}
 SliderRow {
 label: "Interface Scale"
 valueText: Math.round(IslandPrefs.uiScale * 100) + "%"
 minVal: 0.8; maxVal: 1.6; stepSize: 0.05; tickCount: 9
 currentVal: IslandPrefs.uiScale
 onValueMoved: v => IslandPrefs.setScale(v)
 }
 RowDivider {}
 // Font selector row like "Body font [ SF Compact Text ]"
 Item {
 width: parent.width
 height: Theme.px(46)
 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "System & UI Font"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Rectangle {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(210)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: fontBtnMa.containsMouse ? win.bgControlHover : win.bgControl
 border.width: 1
 border.color: win.borderControl
 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(10)
 anchors.verticalCenter: parent.verticalCenter
 text: IslandPrefs.fontFamily
 color: win.textPrimary
 font.family: IslandPrefs.fontFamily
 font.pixelSize: Theme.fpx(11)
 elide: Text.ElideRight
 width: parent.width - Theme.px(28)
 }
 Icon {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(7)
 anchors.verticalCenter: parent.verticalCenter
 name: "open_in_new"
 size: Theme.px(13)
 color: win.textMuted
 }
 MouseArea {
 id: fontBtnMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: { win.fontSearch = ""; win.fontPickerExpanded = true; }
 }
 }
 }
 }

 SettingsGroup {
 title: "Cursor"
 SliderRow {
 label: "Cursor Size (" + HyprConf.cursorTheme + ")"
 valueText: HyprConf.cursorSize + " px"
 minVal: 16; maxVal: 48; stepSize: 4; tickCount: 9
 currentVal: HyprConf.cursorSize
 onValueMoved: v => HyprConf.applyCursor(HyprConf.cursorTheme, Math.round(v))
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 3. (monitors)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "monitors"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Brightness & Night Light"
 SliderRow {
 label: "Display Brightness"
 valueText: Math.round(Brightness.level * 100) + "%"
 minVal: 0.05; maxVal: 1.0; stepSize: 0.05; tickCount: 10
 currentVal: Brightness.level
 onValueMoved: v => Brightness.setLevel(v)
 }
 RowDivider {}
 ToggleRow {
 label: "Night Light"
 sublabel: "Warm color filter via hyprsunset"
 checked: SysToggles.nightLight
 onToggled: SysToggles.toggleNightLight()
 }
 RowDivider { visible: SysToggles.nightLight }
 SliderRow {
 visible: SysToggles.nightLight
 label: "Color Temperature"
 valueText: SysToggles.nightTemp + " K"
 minVal: 2500; maxVal: 6500; stepSize: 100; tickCount: 9
 currentVal: SysToggles.nightTemp
 onValueMoved: v => SysToggles.setNightTemp(v)
 }
 }

 SettingsGroup {
 title: "Monitors"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 Repeater {
 model: HyprConf.monitors
 PillButton {
 required property var modelData
 required property int index
 width: Math.min(Theme.px(200), (parent.width - Theme.px(6) * Math.max(0, HyprConf.monitors.length - 1)) / Math.max(1, HyprConf.monitors.length))
 label: modelData.name + " • " + Math.round(modelData.refreshRate) + "Hz"
 iconName: "monitor"
 active: win.selectedMonitorIdx === index
 onClicked: win.selectedMonitorIdx = index
 }
 }
 }
 }
 RowDivider {}
 Item {
 width: parent.width
 height: monDetailsCol.implicitHeight + Theme.px(20)

 Column {
 id: monDetailsCol
 visible: win.selectedMon !== null
 anchors.left: parent.left
 anchors.right: parent.right
 anchors.top: parent.top
 anchors.margins: Theme.px(12)
 spacing: Theme.px(10)

 Text {
 text: {
 const m = win.selectedMon;
 if (!m) return "";
 const hw = m.hardwareDetails || ({});
 const caps = [];
 if (hw.hdr) caps.push("HDR");
 if (hw.bt2020) caps.push("BT.2020");
 if (hw.vrrCapable) caps.push("VRR");
 return m.description + " (" + m.x + "x" + m.y + ")" + (caps.length ? " • " + caps.join(" / ") : "");
 }
 color: win.textSecondary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 elide: Text.ElideRight
 width: parent.width
 }

 Flow {
 width: parent.width
 spacing: Theme.px(5)
 Repeater {
 model: win.selectedMon && win.selectedMon.availableModes
 ? win.selectedMon.availableModes.slice(0, 12) : []
 PillButton {
 required property string modelData
 width: Theme.px(148)
 label: modelData
 active: {
 const m = win.selectedMon;
 if (!m) return false;
 return modelData === (m.width + "x" + m.height + "@" + Number(m.refreshRate).toFixed(2) + "Hz");
 }
 onClicked: win.commitMonitor({ mode: modelData }, true)
 }
 }
 }

 Row {
 width: parent.width
 spacing: Theme.px(6)
 Repeater {
 model: [1, 1.25, 1.5, 2]
 PillButton {
 required property real modelData
 width: (parent.width - Theme.px(18)) / 4
 label: "Scale " + modelData + "x"
 active: win.selectedMon ? Math.abs(win.selectedMon.scale - modelData) < 0.05 : false
 onClicked: win.commitMonitor({ scale: modelData }, true)
 }
 }
 }
 }
 }
 }

 SettingsGroup {
 visible: win.selectedMon !== null && win.monHasVrr
 title: "Adaptive Sync (VRR) (" + (win.selectedMon ? win.selectedMon.name : "") + ")"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Off"
 active: win.hdrVrr === 0
 onClicked: { win.hdrVrr = 0; win.commitMonitor({ vrr: 0 }, true); }
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Always"
 active: win.hdrVrr === 1
 onClicked: { win.hdrVrr = 1; win.commitMonitor({ vrr: 1 }, true); }
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Fullscreen"
 active: win.hdrVrr === 2
 onClicked: { win.hdrVrr = 2; win.commitMonitor({ vrr: 2 }, true); }
 }
 }
 }
 }

 SettingsGroup {
 visible: win.selectedMon !== null && win.monHasHdr
 title: "HDR & Bit Depth (" + (win.selectedMon ? win.selectedMon.name : "") + ")"

 // Color Management Preset (cm)
 Item {
 width: parent.width
 height: Theme.px(66)
 Column {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(14)
 anchors.rightMargin: Theme.px(14)
 anchors.topMargin: Theme.px(8)
 spacing: Theme.px(6)
 Text {
 text: "Color Management Preset (cm)"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Row {
 width: parent.width
 spacing: Theme.px(5)
 Repeater {
 model: [
 { id: "srgb", name: "sRGB" },
 { id: "wide", name: "Wide" },
 { id: "edid", name: "EDID" },
 { id: "hdr", name: "HDR" },
 { id: "hdredid", name: "HDR EDID" }
 ]
 PillButton {
 required property var modelData
 width: (parent.width - Theme.px(20)) / 5
 height: Theme.px(28)
 label: modelData.name
 active: win.hdrCm === modelData.id
 onClicked: {
 win.hdrCm = modelData.id;
 if (modelData.id === "hdr" || modelData.id === "hdredid")
 win.hdrBitdepth = 10;
 win.commitMonitor({ cm: win.hdrCm, bitdepth: win.hdrBitdepth }, true);
 }
 }
 }
 }
 }
 }
 RowDivider {}

 // Bitdepth
 Item {
 width: parent.width
 height: Theme.px(48)
 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "Color Bit Depth (bitdepth)"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Row {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(6)
 PillButton {
 width: Theme.px(80)
 height: Theme.px(28)
 label: "8-bit"
 active: win.hdrBitdepth === 8
 onClicked: { win.hdrBitdepth = 8; win.commitMonitor({ bitdepth: 8 }, true); }
 }
 PillButton {
 width: Theme.px(80)
 height: Theme.px(28)
 label: "10-bit"
 active: win.hdrBitdepth === 10
 onClicked: { win.hdrBitdepth = 10; win.commitMonitor({ bitdepth: 10 }, true); }
 }
 }
 }

 // HDR Luminance & SDR Tone Mapping controls (visible when HDR profile is active)
 Column {
 visible: win.hdrCm === "hdr" || win.hdrCm === "hdredid"
 width: parent.width
 spacing: 0

 RowDivider {}
 SliderRow {
 label: "SDR Brightness in HDR (sdrbrightness)"
 valueText: win.hdrSdrBrightness.toFixed(2)
 minVal: 0.2; maxVal: 2.0; stepSize: 0.05; tickCount: 10
 currentVal: win.hdrSdrBrightness
 onValueMoved: v => { win.hdrSdrBrightness = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
 }
 RowDivider {}
 SliderRow {
 label: "SDR Saturation (sdrsaturation)"
 valueText: win.hdrSdrSaturation.toFixed(2)
 minVal: 0.5; maxVal: 1.5; stepSize: 0.05; tickCount: 11
 currentVal: win.hdrSdrSaturation
 onValueMoved: v => { win.hdrSdrSaturation = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
 }
 RowDivider {}
 SliderRow {
 label: "SDR Min Luminance (sdr_min_luminance)"
 valueText: win.hdrSdrMinLum.toFixed(2) + " nit"
 minVal: 0.0; maxVal: 0.5; stepSize: 0.01; tickCount: 11
 currentVal: win.hdrSdrMinLum
 onValueMoved: v => { win.hdrSdrMinLum = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
 }
 RowDivider {}
 SliderRow {
 label: "SDR Max Luminance (sdr_max_luminance)"
 valueText: win.hdrSdrMaxLum + " nit"
 minVal: 80; maxVal: 600; stepSize: 10; tickCount: 11
 currentVal: win.hdrSdrMaxLum
 onValueMoved: v => { win.hdrSdrMaxLum = Math.round(v); win.commitMonitor({}, false); }
 }
 RowDivider {}
 ToggleRow {
 label: "Override EDID HDR Luminance"
 sublabel: "Off = use monitor EDID metadata (recommended). Changing forces display modeset."
 checked: win.hdrOverrideEdidLum
 onToggled: {
 win.hdrOverrideEdidLum = !win.hdrOverrideEdidLum;
 win.commitMonitor({}, true);
 }
 }
 Column {
 visible: win.hdrOverrideEdidLum
 width: parent.width
 spacing: 0
 RowDivider {}
 SliderRow {
 label: "HDR Min Luminance (min_luminance)"
 valueText: win.hdrMinLum.toFixed(2) + " nit"
 minVal: 0.0; maxVal: 0.5; stepSize: 0.01; tickCount: 11
 currentVal: win.hdrMinLum
 onValueMoved: v => { win.hdrMinLum = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
 }
 RowDivider {}
 SliderRow {
 label: "HDR Peak Luminance (max_luminance)"
 valueText: win.hdrMaxLum + " nit"
 minVal: 200; maxVal: 1600; stepSize: 50; tickCount: 8
 currentVal: win.hdrMaxLum
 onValueMoved: v => { win.hdrMaxLum = Math.round(v); win.commitMonitor({}, false); }
 }
 RowDivider {}
 SliderRow {
 label: "HDR Max Avg Luminance (max_avg_luminance)"
 valueText: win.hdrMaxAvgLum + " nit"
 minVal: 100; maxVal: 1000; stepSize: 25; tickCount: 10
 currentVal: win.hdrMaxAvgLum
 onValueMoved: v => { win.hdrMaxAvgLum = Math.round(v); win.commitMonitor({}, false); }
 }
 }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 4. (hypr_windows)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "hypr_windows"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Hyprland Layout"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 Repeater {
 model: ["scrolling", "dwindle", "master"]
 PillButton {
 required property string modelData
 width: (parent.width - Theme.px(12)) / 3
 label: modelData
 active: HyprConf.layout === modelData
 onClicked: { HyprConf.layout = modelData; HyprConf.setOption("general:layout", modelData); }
 }
 }
 }
 }
 }

 SettingsGroup {
 title: "Gaps & Borders"
 SliderRow {
 label: "Inner Gaps (gaps_in)"
 valueText: HyprConf.gapsIn + " px"
 minVal: 0; maxVal: 40; stepSize: 1; tickCount: 9
 currentVal: HyprConf.gapsIn
 onValueMoved: v => { HyprConf.gapsIn = Math.round(v); HyprConf.setOption("general:gaps_in", HyprConf.gapsIn, "windowGapsIn"); }
 }
 RowDivider {}
 SliderRow {
 label: "Outer Gaps (gaps_out)"
 valueText: HyprConf.gapsOut + " px"
 minVal: 0; maxVal: 60; stepSize: 1; tickCount: 7
 currentVal: HyprConf.gapsOut
 onValueMoved: v => { HyprConf.gapsOut = Math.round(v); HyprConf.setOption("general:gaps_out", HyprConf.gapsOut, "windowGapsOut"); }
 }
 RowDivider {}
 SliderRow {
 label: "Workspace Gaps (gaps_workspaces)"
 valueText: HyprConf.gapsWorkspaces + " px"
 minVal: 0; maxVal: 60; stepSize: 2; tickCount: 7
 currentVal: HyprConf.gapsWorkspaces
 onValueMoved: v => { HyprConf.gapsWorkspaces = Math.round(v); HyprConf.setOption("general:gaps_workspaces", HyprConf.gapsWorkspaces, "workspaceGaps"); }
 }
 RowDivider {}
 SliderRow {
 label: "Border Size (border_size)"
 valueText: HyprConf.borderSize + " px"
 minVal: 0; maxVal: 8; stepSize: 1; tickCount: 9
 currentVal: HyprConf.borderSize
 onValueMoved: v => { HyprConf.borderSize = Math.round(v); HyprConf.setOption("general:border_size", HyprConf.borderSize, "windowBorderSize"); }
 }
 RowDivider {}
 ToggleRow {
 label: "Allow Tearing (allow_tearing)"
 checked: HyprConf.allowTearing
 onToggled: { HyprConf.allowTearing = !HyprConf.allowTearing; HyprConf.setOption("general:allow_tearing", HyprConf.allowTearing); }
 }
 }

 SettingsGroup {
 title: "Scrolling & Dwindle"
 SliderRow {
 label: "Scrolling Column Width"
 valueText: Math.round(HyprConf.scrollingColumnWidth * 100) + "%"
 minVal: 0.25; maxVal: 1.0; stepSize: 0.05; tickCount: 8
 currentVal: HyprConf.scrollingColumnWidth
 onValueMoved: v => { HyprConf.scrollingColumnWidth = Math.round(v * 100) / 100; HyprConf.setOption("scrolling:column_width", HyprConf.scrollingColumnWidth); }
 }
 RowDivider {}
 ToggleRow {
 label: "Scrolling: Follow Focus"
 checked: HyprConf.scrollingFollowFocus
 onToggled: { HyprConf.scrollingFollowFocus = !HyprConf.scrollingFollowFocus; HyprConf.setOption("scrolling:follow_focus", HyprConf.scrollingFollowFocus); }
 }
 RowDivider {}
 ToggleRow {
 label: "Dwindle: Preserve Split"
 checked: HyprConf.dwindlePreserveSplit
 onToggled: { HyprConf.dwindlePreserveSplit = !HyprConf.dwindlePreserveSplit; HyprConf.setOption("dwindle:preserve_split", HyprConf.dwindlePreserveSplit); }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 5. (hypr_decor)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "hypr_decor"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Shape & Opacity"
 SliderRow {
 label: "Corner Rounding (rounding)"
 valueText: HyprConf.rounding + " px"
 minVal: 0; maxVal: 36; stepSize: 1; tickCount: 10
 currentVal: HyprConf.rounding
 onValueMoved: v => { HyprConf.rounding = Math.round(v); HyprConf.setOption("decoration:rounding", HyprConf.rounding, "windowRounding"); }
 }
 RowDivider {}
 SliderRow {
 label: "Active Window Opacity"
 valueText: Math.round(HyprConf.activeOpacity * 100) + "%"
 minVal: 0.5; maxVal: 1.0; stepSize: 0.05; tickCount: 11
 currentVal: HyprConf.activeOpacity
 onValueMoved: v => { HyprConf.activeOpacity = Math.round(v * 100) / 100; HyprConf.setOption("decoration:active_opacity", HyprConf.activeOpacity); }
 }
 RowDivider {}
 SliderRow {
 label: "Inactive Window Opacity"
 valueText: Math.round(HyprConf.inactiveOpacity * 100) + "%"
 minVal: 0.5; maxVal: 1.0; stepSize: 0.05; tickCount: 11
 currentVal: HyprConf.inactiveOpacity
 onValueMoved: v => { HyprConf.inactiveOpacity = Math.round(v * 100) / 100; HyprConf.setOption("decoration:inactive_opacity", HyprConf.inactiveOpacity); }
 }
 }

 SettingsGroup {
 title: "Blur"
 ToggleRow {
 label: "Enable Blur"
 checked: HyprConf.blurEnabled
 onToggled: { HyprConf.blurEnabled = !HyprConf.blurEnabled; HyprConf.setOption("decoration:blur:enabled", HyprConf.blurEnabled, "blurEnabled"); }
 }
 RowDivider {}
 SliderRow {
 label: "Blur Size (size)"
 valueText: HyprConf.blurSize + " px"
 minVal: 1; maxVal: 20; stepSize: 1; tickCount: 10
 currentVal: HyprConf.blurSize
 onValueMoved: v => { HyprConf.blurSize = Math.round(v); HyprConf.setOption("decoration:blur:size", HyprConf.blurSize, "blurSize"); }
 }
 RowDivider {}
 SliderRow {
 label: "Blur Passes (passes)"
 valueText: String(HyprConf.blurPasses)
 minVal: 1; maxVal: 6; stepSize: 1; tickCount: 6
 currentVal: HyprConf.blurPasses
 onValueMoved: v => { HyprConf.blurPasses = Math.round(v); HyprConf.setOption("decoration:blur:passes", HyprConf.blurPasses, "blurPasses"); }
 }
 RowDivider {}
 ToggleRow {
 label: "X-Ray Blur"
 checked: HyprConf.blurXray
 onToggled: { HyprConf.blurXray = !HyprConf.blurXray; HyprConf.setOption("decoration:blur:xray", HyprConf.blurXray, "blurXray"); }
 }
 RowDivider {}
 ToggleRow {
 label: "Blur Popups (popups)"
 checked: HyprConf.blurPopups
 onToggled: { HyprConf.blurPopups = !HyprConf.blurPopups; HyprConf.setOption("decoration:blur:popups", HyprConf.blurPopups, "blurPopups"); }
 }
 }

 SettingsGroup {
 title: "Shadow"
 ToggleRow {
 label: "Enable Shadows"
 checked: HyprConf.shadowEnabled
 onToggled: { HyprConf.shadowEnabled = !HyprConf.shadowEnabled; HyprConf.setOption("decoration:shadow:enabled", HyprConf.shadowEnabled, "shadowEnabled"); }
 }
 RowDivider {}
 SliderRow {
 label: "Shadow Range (range)"
 valueText: HyprConf.shadowRange + " px"
 minVal: 0; maxVal: 50; stepSize: 1; tickCount: 11
 currentVal: HyprConf.shadowRange
 onValueMoved: v => { HyprConf.shadowRange = Math.round(v); HyprConf.setOption("decoration:shadow:range", HyprConf.shadowRange, "shadowRange"); }
 }
 RowDivider {}
 SliderRow {
 label: "Shadow Softness (render_power)"
 valueText: String(HyprConf.shadowRenderPower)
 minVal: 1; maxVal: 4; stepSize: 1; tickCount: 4
 currentVal: HyprConf.shadowRenderPower
 onValueMoved: v => { HyprConf.shadowRenderPower = Math.round(v); HyprConf.setOption("decoration:shadow:render_power", HyprConf.shadowRenderPower, "shadowRenderPower"); }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 6. (hypr_anim)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "hypr_anim"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Motion & Modes"
 ToggleRow {
 label: "Game Mode"
 sublabel: "Disables animations, blur, and gaps"
 checked: SysToggles.gameMode
 onToggled: SysToggles.toggleGameMode()
 }
 RowDivider {}
 ToggleRow {
 label: "Hyprland Animations"
 checked: HyprConf.animationsEnabled
 onToggled: { HyprConf.animationsEnabled = !HyprConf.animationsEnabled; HyprConf.setOption("animations:enabled", HyprConf.animationsEnabled); }
 }
 RowDivider {}
 ToggleRow {
 label: "Animate Manual Resizes"
 checked: HyprConf.animateManualResizes
 onToggled: { HyprConf.animateManualResizes = !HyprConf.animateManualResizes; HyprConf.setOption("misc:animate_manual_resizes", HyprConf.animateManualResizes); }
 }
 RowDivider {}
 ToggleRow {
 label: "Animate Mouse Dragging"
 checked: HyprConf.animateMouseDragging
 onToggled: { HyprConf.animateMouseDragging = !HyprConf.animateMouseDragging; HyprConf.setOption("misc:animate_mouse_windowdragging", HyprConf.animateMouseDragging); }
 }
 }

 SettingsGroup {
 title: "Render & DPMS"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 Repeater {
 model: [
 { val: 0, name: "VRR: Off" },
 { val: 1, name: "VRR: Always" },
 { val: 2, name: "VRR: Fullscreen" }
 ]
 PillButton {
 required property var modelData
 width: (parent.width - Theme.px(12)) / 3
 label: modelData.name
 active: HyprConf.vrr === modelData.val
 onClicked: { HyprConf.vrr = modelData.val; HyprConf.setOption("misc:vrr", modelData.val); }
 }
 }
 }
 }
 RowDivider {}
 ToggleRow {
 label: "Direct Scanout"
 checked: HyprConf.directScanout > 0
 onToggled: { HyprConf.directScanout = HyprConf.directScanout > 0 ? 0 : 1; HyprConf.setOption("render:direct_scanout", HyprConf.directScanout); }
 }
 RowDivider {}
 ToggleRow {
 label: "Disable Hardware Cursors"
 checked: HyprConf.noHardwareCursors
 onToggled: { HyprConf.noHardwareCursors = !HyprConf.noHardwareCursors; HyprConf.setOption("cursor:no_hardware_cursors", HyprConf.noHardwareCursors); }
 }
 RowDivider {}
 ToggleRow {
 label: "Wake Display on Mouse Move (DPMS)"
 checked: HyprConf.mouseMoveDpms
 onToggled: { HyprConf.mouseMoveDpms = !HyprConf.mouseMoveDpms; HyprConf.setOption("misc:mouse_move_enables_dpms", HyprConf.mouseMoveDpms); }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 7. (input)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "input"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Keyboard (" + (Keyboard.layout || "—") + ")"

 // Keyboard layouts (kb_layout)
 Item {
 width: parent.width
 height: Theme.px(84)
 Column {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(14)
 anchors.rightMargin: Theme.px(14)
 anchors.topMargin: Theme.px(10)
 spacing: Theme.px(8)
 Item {
 width: parent.width
 height: Theme.px(28)
 Text {
 anchors.left: parent.left
 anchors.verticalCenter: parent.verticalCenter
 text: "Keyboard Layouts (kb_layout)"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Rectangle {
 anchors.right: parent.right
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(190)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: kbLayEdit.activeFocus ? win.accentWhite : win.borderControl
 TextInput {
 id: kbLayEdit
 anchors.fill: parent
 anchors.leftMargin: Theme.px(9)
 anchors.rightMargin: Theme.px(9)
 verticalAlignment: TextInput.AlignVCenter
 text: HyprConf.kbLayout
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(11)
 Connections {
 target: HyprConf
 function onKbLayoutChanged() { if (!kbLayEdit.activeFocus) kbLayEdit.text = HyprConf.kbLayout; }
 }
 onEditingFinished: {
 const v = text.trim();
 if (v) HyprConf.setKeyboardConfig(v, HyprConf.kbOptions);
 else text = HyprConf.kbLayout;
 }
 }
 }
 }
 Row {
 width: parent.width
 spacing: Theme.px(5)
 Repeater {
 model: ["us", "ru", "ua", "de", "fr", "es", "pl", "kz", "by"]
 PillButton {
 required property string modelData
 height: Theme.px(26)
 width: (parent.width - Theme.px(40)) / 9
 label: modelData.toUpperCase()
 active: {
 const arr = (HyprConf.kbLayout || "").split(",").map(s => s.trim().toLowerCase());
 return arr.indexOf(modelData) !== -1;
 }
 onClicked: {
 let arr = (HyprConf.kbLayout || "").split(",").map(s => s.trim().toLowerCase()).filter(s => s.length > 0);
 const idx = arr.indexOf(modelData);
 if (idx !== -1) {
 if (arr.length > 1) arr.splice(idx, 1);
 } else {
 arr.push(modelData);
 }
 HyprConf.setKeyboardConfig(arr.join(","), HyprConf.kbOptions);
 }
 }
 }
 }
 }
 }
 RowDivider {}

 // Layout switch bind (kb_options)
 Item {
 width: parent.width
 height: Theme.px(86)
 Column {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(14)
 anchors.rightMargin: Theme.px(14)
 anchors.topMargin: Theme.px(10)
 spacing: Theme.px(8)
 Item {
 width: parent.width
 height: Theme.px(28)
 Text {
 anchors.left: parent.left
 anchors.verticalCenter: parent.verticalCenter
 text: "Layout Switch Keybind"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Rectangle {
 anchors.right: parent.right
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(190)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: kbOptEdit.activeFocus ? win.accentWhite : win.borderControl
 TextInput {
 id: kbOptEdit
 anchors.fill: parent
 anchors.leftMargin: Theme.px(9)
 anchors.rightMargin: Theme.px(9)
 verticalAlignment: TextInput.AlignVCenter
 text: HyprConf.kbOptions
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(10.5)
 Connections {
 target: HyprConf
 function onKbOptionsChanged() { if (!kbOptEdit.activeFocus) kbOptEdit.text = HyprConf.kbOptions; }
 }
 onEditingFinished: HyprConf.setKeyboardConfig(HyprConf.kbLayout, text.trim())
 }
 }
 }
 Row {
 width: parent.width
 spacing: Theme.px(5)
 Repeater {
 model: [
 { opt: "grp:alt_shift_toggle", name: "Alt+Shift" },
 { opt: "grp:ctrl_shift_toggle", name: "Ctrl+Shift" },
 { opt: "grp:win_space_toggle", name: "Win+Space" },
 { opt: "grp:caps_toggle", name: "Caps Lock" },
 { opt: "grp:shifts_toggle", name: "Shift+Shift" }
 ]
 PillButton {
 required property var modelData
 height: Theme.px(26)
 width: (parent.width - Theme.px(20)) / 5
 label: modelData.name
 active: (HyprConf.kbOptions || "").indexOf(modelData.opt) !== -1
 onClicked: {
 const existing = (HyprConf.kbOptions || "").split(",").map(s => s.trim()).filter(s => s.length > 0 && !s.startsWith("grp:"));
 existing.unshift(modelData.opt);
 HyprConf.setKeyboardConfig(HyprConf.kbLayout, existing.join(","));
 }
 }
 }
 }
 }
 }
 RowDivider {}

 SliderRow {
 label: "Repeat Delay (repeat_delay)"
 valueText: HyprConf.repeatDelay + " ms"
 minVal: 150; maxVal: 600; stepSize: 25; tickCount: 10
 currentVal: HyprConf.repeatDelay
 onValueMoved: v => { HyprConf.repeatDelay = Math.round(v); HyprConf.setOption("input:repeat_delay", HyprConf.repeatDelay); }
 }
 RowDivider {}
 SliderRow {
 label: "Repeat Rate (repeat_rate)"
 valueText: HyprConf.repeatRate + " /s"
 minVal: 10; maxVal: 80; stepSize: 5; tickCount: 8
 currentVal: HyprConf.repeatRate
 onValueMoved: v => { HyprConf.repeatRate = Math.round(v); HyprConf.setOption("input:repeat_rate", HyprConf.repeatRate); }
 }
 RowDivider {}
 ToggleRow {
 label: "NumLock by Default"
 checked: HyprConf.numlockByDefault
 onToggled: { HyprConf.numlockByDefault = !HyprConf.numlockByDefault; HyprConf.setOption("input:numlock_by_default", HyprConf.numlockByDefault); }
 }
 }

 SettingsGroup {
 title: "Mouse & Touchpad"
 SliderRow {
 label: "Mouse Sensitivity"
 valueText: HyprConf.mouseSensitivity.toFixed(2)
 minVal: -1.0; maxVal: 1.0; stepSize: 0.05; tickCount: 9
 currentVal: HyprConf.mouseSensitivity
 onValueMoved: v => { HyprConf.mouseSensitivity = Math.round(v * 100) / 100; HyprConf.setOption("input:sensitivity", HyprConf.mouseSensitivity); }
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Adaptive"
 active: HyprConf.accelProfile !== "flat"
 onClicked: { HyprConf.accelProfile = "adaptive"; HyprConf.setOption("input:accel_profile", "adaptive"); }
 }
 PillButton {
 width: (parent.width - Theme.px(6)) / 2
 label: "Flat (No Accel)"
 active: HyprConf.accelProfile === "flat"
 onClicked: { HyprConf.accelProfile = "flat"; HyprConf.setOption("input:accel_profile", "flat"); }
 }
 }
 }
 RowDivider {}
 ToggleRow {
 label: "Natural Scroll (Mouse)"
 checked: HyprConf.naturalScroll
 onToggled: { HyprConf.naturalScroll = !HyprConf.naturalScroll; HyprConf.setOption("input:natural_scroll", HyprConf.naturalScroll); }
 }
 RowDivider {}
 ToggleRow {
 label: "Natural Scroll (Touchpad)"
 checked: HyprConf.touchpadNaturalScroll
 onToggled: { HyprConf.touchpadNaturalScroll = !HyprConf.touchpadNaturalScroll; HyprConf.setOption("input:touchpad:natural_scroll", HyprConf.touchpadNaturalScroll); }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 8. (keybinds_apps)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "keybinds_apps"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Default Apps (variables.lua)"
 Repeater {
 model: [
 { label: "Terminal", key: "terminal", prop: "appTerminal" },
 { label: "Browser", key: "browser", prop: "appBrowser" },
 { label: "Code Editor", key: "editor", prop: "appEditor" },
 { label: "File Manager", key: "fileExplorer", prop: "appFileExplorer" },
 { label: "Audio Mixer", key: "audioSettings", prop: "appAudioSettings" }
 ]
 Column {
 required property var modelData
 required property int index
 width: parent.width
 RowDivider { visible: index > 0 }
 Item {
 width: parent.width
 height: Theme.px(44)
 Text {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: modelData.label
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 Rectangle {
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(210)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: appEdit.activeFocus ? win.accentWhite : win.borderControl
 TextInput {
 id: appEdit
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 verticalAlignment: TextInput.AlignVCenter
 text: HyprConf[modelData.prop] || ""
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(11)
 onEditingFinished: HyprConf.updateVariableLua(modelData.key, text.trim())
 }
 }
 }
 }
 }
 }

 SettingsGroup {
 title: "Keybinds (" + HyprConf.binds.length + ")"
 Item {
 width: parent.width
 height: Theme.px(46)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(8)
 spacing: Theme.px(6)
 Rectangle {
 width: parent.width - Theme.px(116)
 height: parent.height
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: win.borderSubtle
 TextInput {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 verticalAlignment: TextInput.AlignVCenter
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 onTextChanged: win.bindSearch = text
 Text {
 visible: parent.text.length === 0
 anchors.verticalCenter: parent.verticalCenter
 text: "Search by action or key..."
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 }
 }
 }
 PillButton {
 width: Theme.px(110)
 height: parent.height
 label: win.showAddBind ? "Cancel" : "+ Add"
 active: win.showAddBind
 onClicked: win.showAddBind = !win.showAddBind
 }
 }
 }

 // Add new keybind form
 Column {
 visible: win.showAddBind
 width: parent.width
 spacing: 0
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(84)
 Column {
 anchors.fill: parent
 anchors.margins: Theme.px(10)
 spacing: Theme.px(6)
 Row {
 width: parent.width
 spacing: Theme.px(6)
 Rectangle {
 width: Theme.px(170)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: addKeysIn.activeFocus ? win.accentWhite : win.borderControl
 TextInput {
 id: addKeysIn
 anchors.fill: parent
 anchors.leftMargin: Theme.px(8)
 anchors.rightMargin: Theme.px(8)
 verticalAlignment: TextInput.AlignVCenter
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(10.5)
 onTextChanged: win.newBindKeys = text
 Text {
 visible: parent.text.length === 0
 anchors.verticalCenter: parent.verticalCenter
 text: "SUPER + T"
 color: win.textMuted
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(10.5)
 }
 }
 }
 Rectangle {
 width: parent.width - Theme.px(176)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: addCmdIn.activeFocus ? win.accentWhite : win.borderControl
 TextInput {
 id: addCmdIn
 anchors.fill: parent
 anchors.leftMargin: Theme.px(8)
 anchors.rightMargin: Theme.px(8)
 verticalAlignment: TextInput.AlignVCenter
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(10.5)
 onTextChanged: win.newBindCmd = text
 Text {
 visible: parent.text.length === 0
 anchors.verticalCenter: parent.verticalCenter
 text: "Command (e.g. foot or firefox)"
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(10.5)
 }
 }
 }
 }
 PillButton {
 width: parent.width
 height: Theme.px(28)
 label: "Save New Keybind"
 active: win.newBindKeys.trim().length > 0 && win.newBindCmd.trim().length > 0
 onClicked: {
 if (!win.newBindKeys.trim() || !win.newBindCmd.trim()) return;
 HyprConf.addKeybind(win.newBindKeys, win.newBindCmd);
 addKeysIn.text = "";
 addCmdIn.text = "";
 win.showAddBind = false;
 }
 }
 }
 }
 }

 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(42)
 Flickable {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 contentWidth: catFilterRow.implicitWidth
 contentHeight: height
 clip: true
 Row {
 id: catFilterRow
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(5)
 Repeater {
 model: ["All", "Island", "Custom", "Windows", "Workspaces", "Apps", "Screenshots", "System"]
 PillButton {
 required property string modelData
 height: Theme.px(26)
 width: Math.max(Theme.px(56), lblMeasure.implicitWidth + Theme.px(18))
 label: modelData
 active: win.bindCatFilter === modelData
 onClicked: win.bindCatFilter = modelData
 Text {
 id: lblMeasure
 visible: false
 text: modelData
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11)
 }
 }
 }
 }
 }
 }
 RowDivider {}
 Column {
 width: parent.width
 spacing: 0
 Repeater {
 model: {
 const q = win.bindSearch.trim().toLowerCase();
 const cat = win.bindCatFilter;
 const list = HyprConf.binds || [];
 return list.filter(b => {
 if (cat !== "All" && b.category !== cat) return false;
 if (!q) return true;
 return (b.label || "").toLowerCase().indexOf(q) !== -1 ||
 (b.keys || "").toLowerCase().indexOf(q) !== -1 ||
 (b.category || "").toLowerCase().indexOf(q) !== -1;
 });
 }
 delegate: Column {
 required property var modelData
 required property int index
 width: parent.width
 RowDivider { visible: index > 0 }
 Item {
 width: parent.width
 height: Theme.px(46)

 Column {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.right: keyBox.left
 anchors.rightMargin: Theme.px(10)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(1)

 Text {
 textFormat: Text.PlainText
 text: modelData.label || ""
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 elide: Text.ElideRight
 width: parent.width
 }
 Text {
 textFormat: Text.PlainText
 text: modelData.category
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(9.5)
 }
 }

 // Editable keybind input + delete button
 Row {
 id: keyBox
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(6)

 Rectangle {
 width: Theme.px(175)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: win.bgControl
 border.width: 1
 border.color: kbEdit.activeFocus ? win.accentWhite : win.borderControl

 TextInput {
 id: kbEdit
 anchors.fill: parent
 anchors.leftMargin: Theme.px(9)
 anchors.rightMargin: Theme.px(9)
 verticalAlignment: TextInput.AlignVCenter
 horizontalAlignment: TextInput.AlignRight
 text: modelData.keys || ""
 color: win.textPrimary
 font.family: Theme.monoFamily
 font.pixelSize: Theme.fpx(10.5)
 onEditingFinished: {
 const v = text.trim();
 if (v && v !== modelData.keys) {
 HyprConf.editKeybind(modelData, v, modelData.cmd);
 } else if (!v) {
 text = modelData.keys || "";
 }
 }
 }
 }

 Rectangle {
 width: Theme.px(28)
 height: Theme.px(28)
 radius: Theme.px(7)
 color: delBindMa.containsMouse ? "#3A1C1E" : win.bgControl
 border.width: 1
 border.color: delBindMa.containsMouse ? Theme.alert : win.borderControl

 Icon {
 anchors.centerIn: parent
 name: "delete"
 size: Theme.px(14)
 color: delBindMa.containsMouse ? Theme.alert : win.textMuted
 }
 MouseArea {
 id: delBindMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: HyprConf.deleteKeybind(modelData)
 }
 }
 }
 }
 }
 }
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 9. (audio_media)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "audio_media"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "Audio Output & Microphone"
 SliderRow {
 label: Audio.sinkName || "Audio Output"
 valueText: Math.round(Audio.volume * 100) + "%"
 minVal: 0; maxVal: 1.0; stepSize: 0.02; tickCount: 11
 currentVal: Audio.volume
 onValueMoved: v => Audio.setVolume(v)
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: Audio.muted ? "Muted" : "Sound On"
 iconName: Audio.muted ? "volume_off" : "volume_up"
 active: Audio.muted
 onClicked: Audio.toggleMute()
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: Audio.micMuted ? "Mic Muted" : "Mic Active"
 iconName: Audio.micMuted ? "mic_off" : "mic"
 active: Audio.micMuted
 onClicked: Audio.toggleMic()
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Cycle Output"
 iconName: "swap_horiz"
 onClicked: Audio.cycleSink()
 }
 }
 }
 }

 SettingsGroup {
 title: "Screen Recording"
 Item {
 width: parent.width
 height: Theme.px(48)
 Row {
 anchors.fill: parent
 anchors.margins: Theme.px(9)
 spacing: Theme.px(6)
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "FPS: " + Recorder.fps
 onClicked: Recorder.fps = (Recorder.fps === 60 ? 30 : 60)
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Codec: " + Recorder.codec.toUpperCase()
 onClicked: {
 const opts = ["auto", "hevc", "h264"];
 Recorder.codec = opts[(opts.indexOf(Recorder.codec) + 1) % opts.length];
 }
 }
 PillButton {
 width: (parent.width - Theme.px(12)) / 3
 label: "Timer: " + IslandPrefs.recCountdown + "s"
 onClicked: IslandPrefs.cycleRecCountdown()
 }
 }
 }
 RowDivider {}
 ToggleRow {
 label: "Record Desktop Audio"
 checked: Recorder.audioDesktop
 onToggled: Recorder.audioDesktop = !Recorder.audioDesktop
 }
 RowDivider {}
 ToggleRow {
 label: "Record Microphone"
 checked: Recorder.audioMic
 onToggled: Recorder.audioMic = !Recorder.audioMic
 }
 RowDivider {}
 ToggleRow {
 label: "Show Cursor in Recording"
 checked: Recorder.showCursor
 onToggled: Recorder.showCursor = !Recorder.showCursor
 }
 }
 }

 // ═══════════════════════════════════════════════════════
 // 10. (system)
 // ═══════════════════════════════════════════════════════
 Column {
 visible: win.activeCat === "system"
 width: parent.width
 spacing: Theme.px(16)

 SettingsGroup {
 title: "System"
 Item {
 width: parent.width
 height: Theme.px(42)
 Text {
 anchors.left: parent.left; anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "User"
 color: win.textPrimary; font.family: Theme.fontFamily; font.pixelSize: Theme.fpx(12)
 }
 Text {
 anchors.right: parent.right; anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: (Quickshell.env("USER") || "user") + " @ " + Paths.hostname
 color: win.textSecondary; font.family: Theme.monoFamily; font.pixelSize: Theme.fpx(11)
 }
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(42)
 Text {
 anchors.left: parent.left; anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "Hyprland / Uptime"
 color: win.textPrimary; font.family: Theme.fontFamily; font.pixelSize: Theme.fpx(12)
 }
 Text {
 anchors.right: parent.right; anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: (HyprConf.hyprVersion || "Wayland") + " • " + SysInfo.uptime
 color: win.textSecondary; font.family: Theme.monoFamily; font.pixelSize: Theme.fpx(11)
 }
 }
 RowDivider {}
 Item {
 width: parent.width
 height: Theme.px(42)
 Text {
 anchors.left: parent.left; anchors.leftMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "Resources"
 color: win.textPrimary; font.family: Theme.fontFamily; font.pixelSize: Theme.fpx(12)
 }
 Text {
 anchors.right: parent.right; anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 text: "CPU " + Math.round(SysInfo.cpu * 100) + "% (" + Math.round(SysInfo.cpuTemp) + "°C) • RAM " + SysInfo.memUsedGb.toFixed(1) + "/" + SysInfo.memTotalGb.toFixed(1) + " GB"
 color: win.textSecondary; font.family: Theme.monoFamily; font.pixelSize: Theme.fpx(11)
 }
 }
 }

 SettingsGroup {
 title: "Maintenance"
 ActionRow {
 label: "Refresh Hyprland Status"
 actionText: "Refresh"
 onTriggered: HyprConf.refreshAll()
 }
 RowDivider {}
 ActionRow {
 label: "Reset Island Preferences"
 actionText: "Reset"
 onTriggered: IslandPrefs.resetDefaults()
 }
 RowDivider {}
 ActionRow {
 label: "Reset Hyprland Overrides"
 actionText: "Reset"
 onTriggered: HyprConf.resetHyprOverrides()
 }
 }
 }
 }
 }

 // Minimal vertical scroll indicator
 Rectangle {
 visible: win.searchQuery.trim().length === 0 && contentFlick.contentHeight > contentFlick.height
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(4)
 width: Theme.px(3)
 radius: width / 2
 color: Qt.rgba(1, 1, 1, 0.16)
 height: Math.max(Theme.px(28), contentFlick.height * (contentFlick.height / Math.max(1, contentFlick.contentHeight)))
 y: (contentFlick.contentY / Math.max(1, contentFlick.contentHeight - contentFlick.height)) * (contentFlick.height - height)
 }

 // ── Global Search Results Overlay (every parameter across all categories) ──
 Rectangle {
 visible: win.searchQuery.trim().length > 0
 anchors.fill: parent
 color: win.bgMain
 z: 20

 Flickable {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(16)
 anchors.rightMargin: Theme.px(16)
 anchors.bottomMargin: Theme.px(14)
 contentWidth: width
 contentHeight: searchResCol.implicitHeight + Theme.px(20)
 clip: true

 Column {
 id: searchResCol
 width: parent.width
 spacing: Theme.px(14)

 SettingsGroup {
 title: "Search Results (" + win.searchResults.length + ")"

 Item {
 visible: win.searchResults.length === 0
 width: parent.width
 height: Theme.px(80)
 Text {
 anchors.centerIn: parent
 text: "No settings found for \"" + win.searchQuery.trim() + "\""
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 }
 }

 Repeater {
 model: win.searchResults
 delegate: Column {
 id: srDelegate
 required property var modelData
 required property int index
 width: parent.width
 RowDivider { visible: index > 0 }
 Item {
 width: parent.width
 height: Theme.px(52)

 Rectangle {
 anchors.fill: parent
 radius: Theme.px(10)
 color: srMa.containsMouse ? Qt.rgba(1, 1, 1, 0.04) : Qt.transparent
 }

 Row {
 anchors.left: parent.left
 anchors.leftMargin: Theme.px(14)
 anchors.right: srArrow.left
 anchors.rightMargin: Theme.px(10)
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(10)

 Rectangle {
 anchors.verticalCenter: parent.verticalCenter
 width: Theme.px(28); height: width; radius: width / 2
 color: win.bgControl
 Icon {
 anchors.centerIn: parent
 name: srDelegate.modelData.icon || "tune"
 size: Theme.px(14)
 color: win.textSecondary
 }
 }

 Column {
 anchors.verticalCenter: parent.verticalCenter
 spacing: Theme.px(1)
 width: parent.width - Theme.px(40)
 Text {
 text: srDelegate.modelData.label
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(12)
 elide: Text.ElideRight
 width: parent.width
 }
 Text {
 text: srDelegate.modelData.catName + " • " + srDelegate.modelData.sub
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(10)
 elide: Text.ElideRight
 width: parent.width
 }
 }
 }

 Icon {
 id: srArrow
 anchors.right: parent.right
 anchors.rightMargin: Theme.px(14)
 anchors.verticalCenter: parent.verticalCenter
 name: "arrow_forward"
 size: Theme.px(14)
 color: srMa.containsMouse ? win.textPrimary : win.textMuted
 }

 MouseArea {
 id: srMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: win.openSearchResult(srDelegate.modelData.cat, srDelegate.modelData.action || "")
 }
 }
 }
 }
 }
 }
 }
 }
 }
 }
 }

 // ── Centered Modal Font Picker with Live Preview & Font Size Slider ──
 Rectangle {
 visible: win.fontPickerExpanded
 anchors.fill: parent
 color: Qt.rgba(0, 0, 0, 0.72)
 z: 100

 MouseArea {
 anchors.fill: parent
 onClicked: win.fontPickerExpanded = false
 }

 Rectangle {
 anchors.centerIn: parent
 width: Math.min(parent.width - Theme.px(60), Theme.px(560))
 height: Math.min(parent.height - Theme.px(60), Theme.px(520))
 radius: Theme.px(16)
 color: "#0C0C0E"
 border.width: 1
 border.color: Qt.rgba(1, 1, 1, 0.12)

 // Absorb clicks inside modal
 MouseArea { anchors.fill: parent }

 ColumnLayout {
 anchors.fill: parent
 anchors.margins: Theme.px(16)
 spacing: Theme.px(12)

 // Header
 RowLayout {
 Layout.fillWidth: true
 Text {
 Layout.fillWidth: true
 text: "Font & Size Picker"
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(14)
 font.weight: Font.DemiBold
 }
 Rectangle {
 width: Theme.px(26); height: width; radius: Theme.px(8)
 color: closeFmMa.containsMouse ? win.bgControlHover : win.bgControl
 Icon {
 anchors.centerIn: parent
 name: "close"
 size: Theme.px(14)
 color: win.textPrimary
 }
 MouseArea {
 id: closeFmMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: win.fontPickerExpanded = false
 }
 }
 }

 // Live Preview Card
 Rectangle {
 Layout.fillWidth: true
 Layout.preferredHeight: Theme.px(108)
 radius: Theme.px(12)
 color: win.bgCard
 border.width: 1
 border.color: win.borderSubtle

 Column {
 anchors.fill: parent
 anchors.margins: Theme.px(14)
 spacing: Theme.px(6)

 Text {
 text: IslandPrefs.fontFamily + " • " + IslandPrefs.fontSize + " px"
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(10)
 }
 Text {
 text: "AaBbCc — 0123456789"
 color: win.textPrimary
 font.family: IslandPrefs.fontFamily
 font.pixelSize: Theme.fpx(15)
 font.weight: Font.DemiBold
 elide: Text.ElideRight
 width: parent.width
 }
 Text {
 text: "The quick brown fox jumps over the lazy dog. 0123456789"
 color: win.textSecondary
 font.family: IslandPrefs.fontFamily
 font.pixelSize: Theme.fpx(12)
 elide: Text.ElideRight
 width: parent.width
 }
 }
 }

 // Font Size Slider right inside the modal
 Rectangle {
 Layout.fillWidth: true
 Layout.preferredHeight: Theme.px(62)
 radius: Theme.px(12)
 color: win.bgCard
 border.width: 1
 border.color: win.borderSubtle

 SliderRow {
 anchors.fill: parent
 label: "Font Size"
 valueText: IslandPrefs.fontSize + " px"
 minVal: 10; maxVal: 18; stepSize: 1; tickCount: 9
 currentVal: IslandPrefs.fontSize
 onValueMoved: v => {
 const sz = Math.round(v);
 IslandPrefs.setFontSize(sz);
 HyprConf.applySystemFont(IslandPrefs.fontFamily, sz);
 }
 }
 }

 // Font search box
 Rectangle {
 Layout.fillWidth: true
 Layout.preferredHeight: Theme.px(32)
 radius: Theme.px(9)
 color: win.bgControl
 border.width: 1
 border.color: fontModalSearch.activeFocus ? Qt.rgba(1, 1, 1, 0.25) : win.borderSubtle

 Row {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 spacing: Theme.px(7)
 Icon {
 anchors.verticalCenter: parent.verticalCenter
 name: "search"
 size: Theme.px(14)
 color: win.textMuted
 }
 TextInput {
 id: fontModalSearch
 anchors.verticalCenter: parent.verticalCenter
 width: parent.width - Theme.px(24)
 text: win.fontSearch
 color: win.textPrimary
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 clip: true
 onTextChanged: win.fontSearch = text
 Text {
 visible: parent.text.length === 0
 text: "Search fonts..."
 color: win.textMuted
 font.family: Theme.fontFamily
 font.pixelSize: Theme.fpx(11.5)
 }
 }
 }
 }

 // Scrollable font list
 Rectangle {
 Layout.fillWidth: true
 Layout.fillHeight: true
 radius: Theme.px(12)
 color: win.bgCard
 border.width: 1
 border.color: win.borderSubtle
 clip: true

 ListView {
 anchors.fill: parent
 anchors.margins: Theme.px(6)
 spacing: Theme.px(2)
 clip: true
 model: {
 const q = win.fontSearch.trim().toLowerCase();
 return q ? win.allFonts.filter(f => f.toLowerCase().indexOf(q) !== -1) : win.allFonts;
 }
 delegate: Rectangle {
 required property string modelData
 width: ListView.view.width
 height: Theme.px(34)
 radius: Theme.px(8)
 readonly property bool cur: IslandPrefs.fontFamily === modelData
 color: cur ? win.accentWhite : (fmItemMa.containsMouse ? win.bgControlHover : Qt.transparent)

 RowLayout {
 anchors.fill: parent
 anchors.leftMargin: Theme.px(10)
 anchors.rightMargin: Theme.px(10)
 Text {
 Layout.fillWidth: true
 text: modelData
 color: cur ? win.textOnWhite : win.textPrimary
 font.family: modelData
 font.pixelSize: Theme.fpx(12)
 elide: Text.ElideRight
 }
 Text {
 text: "AaBb 123"
 color: cur ? win.textOnWhite : win.textMuted
 font.family: modelData
 font.pixelSize: Theme.fpx(11)
 }
 }

 MouseArea {
 id: fmItemMa
 anchors.fill: parent
 hoverEnabled: true
 cursorShape: Qt.PointingHandCursor
 onClicked: {
 IslandPrefs.setFontFamily(modelData);
 HyprConf.applySystemFont(modelData, IslandPrefs.fontSize);
 }
 }
 }
 }
 }

 // Footer button
 PillButton {
 Layout.fillWidth: true
 Layout.preferredHeight: Theme.px(32)
 label: "Done"
 active: true
 onClicked: win.fontPickerExpanded = false
 }
 }
 }
 }
}
