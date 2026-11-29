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
    readonly property color accentWhite: "#F2F2F5"
    readonly property color accentFillSoft: "#38383E"
    readonly property color textOnWhite: "#08080A"

    // ── Local State & Navigation History ──
    property string searchQuery: ""
    property string activeCat: HyprConf.activeCategory
    property var navHistory: [HyprConf.activeCategory]
    property int navIndex: 0
    property real brightness: 0.8
    property var allFonts: []
    property string fontSearch: ""
    property bool fontPickerExpanded: false
    property string bindSearch: ""
    property string bindCatFilter: "Все"
    property bool showAddBind: false
    property string newBindKeys: ""
    property string newBindCmd: ""
    property int selectedMonitorIdx: 0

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
                base.min_luminance = hdrMinLum;
                base.max_luminance = hdrMaxLum;
                base.max_avg_luminance = hdrMaxAvgLum;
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
    onSelectedMonChanged: syncMonitorDraft(selectedMonitorIdx)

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
        { id: "island",        name: "Остров и панель",     icon: "dock_to_bottom",  kw: "island notch widget clock osd live activity duo" },
        { id: "appearance",    name: "Внешний вид и обои",  icon: "palette",         kw: "theme scale font accent color wallpaper cursor шрифт обои" },
        { id: "monitors",      name: "Мониторы и экран",    icon: "monitor",         kw: "monitor display resolution hz refresh vrr hdr sdr luminance bitdepth night light brightness монитор яркость" },
        { id: "hypr_windows",  name: "Окна и раскладка",    icon: "view_quilt",      kw: "hyprland layout scrolling dwindle master gaps border tearing окна отступы рамки" },
        { id: "hypr_decor",    name: "Декор и эффекты",     icon: "blur_on",         kw: "hyprland rounding opacity blur shadow скругление блюр тени прозрачность" },
        { id: "hypr_anim",     name: "Анимации и рендер",   icon: "animation",       kw: "hyprland animations speed game mode vrr scanout dpms анимации игры" },
        { id: "input",         name: "Ввод и устройства",   icon: "keyboard",        kw: "keyboard layout repeat mouse sensitivity accel touchpad scroll раскладка клавиатура мышь" },
        { id: "keybinds_apps", name: "Приложения и хоткеи", icon: "terminal",        kw: "apps terminal browser editor keybinds shortcuts hotkeys хоткеи клавиши приложения" },
        { id: "audio_media",   name: "Звук и запись",       icon: "volume_up",       kw: "audio mixer volume mic sink recorder fps bitrate codec звук микрофон запись" },
        { id: "system",        name: "О системе",           icon: "settings",        kw: "system cpu ram disk ip uptime reload reset система сброс" }
    ]

    readonly property var allSearchableSettings: [
        // Остров и панель
        { label: "Компактный индикатор в острове", sub: "Погода / CPU / LAN / Скрыть", cat: "island", catName: "Остров и панель", icon: "dock_to_bottom", kw: "индикатор виджет погода cpu сеть остров compact widget" },
        { label: "Секунды на часах (HH:MM:SS)", sub: "Показывать секунды в острове", cat: "island", catName: "Остров и панель", icon: "schedule", kw: "часы секунды время clock seconds" },
        { label: "Авто-сворачивание острова", sub: "Сворачивать при уходе курсора", cat: "island", catName: "Остров и панель", icon: "unfold_less", kw: "сворачивание курсор auto collapse" },
        { label: "Скрывать остров в полноэкранных играх", sub: "Режим скрытия в играх и fullscreen", cat: "island", catName: "Остров и панель", icon: "sports_esports", kw: "игры скрывать fullscreen hide games" },
        { label: "OSD громкости и раскладки", sub: "Всплывающие уведомления острова", cat: "island", catName: "Остров и панель", icon: "notifications", kw: "osd громкость раскладка уведомления" },
        { label: "Live Activity (крылья и Duo)", sub: "Стиль крыльев, медиа, микрофон, буфер", cat: "island", catName: "Остров и панель", icon: "hdr_strong", kw: "live activity крылья duo медиа буфер glow" },
        // Внешний вид и обои
        { label: "Шрифт системы и интерфейса", sub: "Выбор шрифта с предпросмотром", cat: "appearance", catName: "Внешний вид и обои", icon: "font_download", action: "fontModal", kw: "шрифт шрифты семейство типографика font family typeface" },
        { label: "Размер шрифта", sub: "Глобальный размер шрифта (10–18 px)", cat: "appearance", catName: "Внешний вид и обои", icon: "format_size", action: "fontModal", kw: "шрифт шрифты размер кегль font size px" },
        { label: "Масштаб интерфейса (UI Scale)", sub: "Масштабирование элементов острова и окна", cat: "appearance", catName: "Внешний вид и обои", icon: "aspect_ratio", kw: "масштаб размер интерфейс ui scale" },
        { label: "Акцентный цвет", sub: "Цвет активных элементов интерфейса", cat: "appearance", catName: "Внешний вид и обои", icon: "palette", kw: "цвет акцент тема accent color" },
        { label: "Обои рабочего стола", sub: "Выбор файла, папки или случайных обоев", cat: "appearance", catName: "Внешний вид и обои", icon: "wallpaper", kw: "обои фон wallpaper background" },
        { label: "Размер курсора", sub: "Размер и тема курсора мыши", cat: "appearance", catName: "Внешний вид и обои", icon: "mouse", kw: "курсор размер cursor size theme" },
        // Мониторы и экран
        { label: "Яркость экрана", sub: "Регулировка яркости дисплея", cat: "monitors", catName: "Мониторы и экран", icon: "brightness_6", kw: "яркость экран brightness дисплей" },
        { label: "Ночной свет (Night Light)", sub: "Тёплый фильтр и цветовая температура", cat: "monitors", catName: "Мониторы и экран", icon: "bedtime", kw: "ночной свет температура hyprsunset night light" },
        { label: "Разрешение и герцовка монитора", sub: "Выбор режима работы и масштаба", cat: "monitors", catName: "Мониторы и экран", icon: "monitor", kw: "монитор разрешение герцовка частота hz scale" },
        { label: "Адаптивная синхронизация VRR", sub: "Выкл / Всегда / Fullscreen", cat: "monitors", catName: "Мониторы и экран", icon: "sync", kw: "vrr freesync gsync синхронизация монитор" },
        { label: "HDR, глубина цвета и яркость SDR/HDR", sub: "sRGB, HDR EDID, 8/10-bit, sdrbrightness, sdrsaturation, luminance", cat: "monitors", catName: "Мониторы и экран", icon: "hdr_on", kw: "hdr sdr bitdepth 10bit насыщенность яркость luminance sdrbrightness sdrsaturation" },
        // Окна и раскладка
        { label: "Алгоритм раскладки (Layout)", sub: "scrolling / dwindle / master", cat: "hypr_windows", catName: "Окна и раскладка", icon: "view_quilt", kw: "раскладка окон layout scrolling dwindle master" },
        { label: "Внутренние и внешние отступы (Gaps)", sub: "gaps_in, gaps_out, gaps_workspaces", cat: "hypr_windows", catName: "Окна и раскладка", icon: "padding", kw: "отступы гапсы gaps_in gaps_out gaps_workspaces" },
        { label: "Толщина рамки окон (border_size)", sub: "Ширина границ окон в пикселях", cat: "hypr_windows", catName: "Окна и раскладка", icon: "border_style", kw: "рамка бордер border_size" },
        { label: "Разрешить Tearing (allow_tearing)", sub: "Снижение задержки ввода в играх", cat: "hypr_windows", catName: "Окна и раскладка", icon: "bolt", kw: "tearing тиринг игры задержка" },
        // Декор и эффекты
        { label: "Скругление углов окон (rounding)", sub: "Радиус скругления окон Hyprland", cat: "hypr_decor", catName: "Декор и эффекты", icon: "rounded_corner", kw: "скругление углы rounding radius" },
        { label: "Прозрачность окон (opacity)", sub: "Прозрачность активных и неактивных окон", cat: "hypr_decor", catName: "Декор и эффекты", icon: "opacity", kw: "прозрачность opacity active inactive" },
        { label: "Размытие (Blur)", sub: "Включение, радиус, проходы, X-Ray, popups", cat: "hypr_decor", catName: "Декор и эффекты", icon: "blur_on", kw: "блюр размытие blur size passes xray" },
        { label: "Тени окон (Shadow)", sub: "Включение, радиус и мягкость теней", cat: "hypr_decor", catName: "Декор и эффекты", icon: "shadow", kw: "тени shadow range render_power" },
        // Анимации и рендер
        { label: "Режим игры (Game Mode)", sub: "Отключение анимаций, блюра и отступов", cat: "hypr_anim", catName: "Анимации и рендер", icon: "sports_esports", kw: "игра game mode производительность" },
        { label: "Анимации Hyprland", sub: "Главный переключатель и анимация ресайза", cat: "hypr_anim", catName: "Анимации и рендер", icon: "animation", kw: "анимации animations resize" },
        { label: "Direct Scanout и DPMS", sub: "Обход композитора, аппаратный курсор, сон экрана", cat: "hypr_anim", catName: "Анимации и рендер", icon: "memory", kw: "direct scanout dpms hardware cursors" },
        // Ввод и устройства
        { label: "Раскладки клавиатуры (kb_layout)", sub: "Выбор языков клавиатуры (us, ru и др.)", cat: "input", catName: "Ввод и устройства", icon: "language", kw: "раскладка раскладки язык клавиатура kb_layout us ru" },
        { label: "Бинд переключения раскладки", sub: "Alt+Shift, Ctrl+Shift, Win+Space, Caps Lock", cat: "input", catName: "Ввод и устройства", icon: "keyboard", kw: "переключение раскладки бинд kb_options alt shift" },
        { label: "Задержка и скорость повтора клавиш", sub: "repeat_delay, repeat_rate, NumLock", cat: "input", catName: "Ввод и устройства", icon: "speed", kw: "повтор клавиш repeat_delay repeat_rate numlock" },
        { label: "Чувствительность и ускорение мыши", sub: "sensitivity, Adaptive / Flat, Natural Scroll", cat: "input", catName: "Ввод и устройства", icon: "mouse", kw: "мышь чувствительность ускорение flat adaptive scroll тачпад" },
        // Приложения и хоткеи
        { label: "Приложения по умолчанию", sub: "Терминал, браузер, редактор, файлы, микшер", cat: "keybinds_apps", catName: "Приложения и хоткеи", icon: "apps", kw: "приложения терминал браузер редактор terminal browser" },
        { label: "Горячие клавиши (Хоткеи)", sub: "Добавление, изменение и удаление биндов", cat: "keybinds_apps", catName: "Приложения и хоткеи", icon: "keyboard_command_key", kw: "хоткеи горячие клавиши бинды keybinds shortcuts" },
        // Звук и запись
        { label: "Громкость, выход и микрофон", sub: "Переключение устройств, Mute, микрофон", cat: "audio_media", catName: "Звук и запись", icon: "volume_up", kw: "звук громкость микрофон audio volume mic mute" },
        { label: "Запись экрана (gpu-screen-recorder)", sub: "FPS, кодек, таймер, системный звук и микрофон", cat: "audio_media", catName: "Звук и запись", icon: "videocam", kw: "запись видео экран recorder fps codec" },
        // О системе
        { label: "Сведения о системе и сброс настроек", sub: "Версия Hyprland, CPU/RAM, сброс профилей", cat: "system", catName: "О системе", icon: "info", kw: "система версия сброс reset cpu ram uptime" }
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
        HyprConf.refreshAll();
        initFonts();
        syncMonitorDraft();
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

    Timer {
        id: brightDebounce
        interval: 250
        onTriggered: {
            const val = Math.round(win.brightness * 100);
            Quickshell.execDetached(["sh", "-c", "command -v brightnessctl >/dev/null 2>&1 && brightnessctl set " + val + "% >/dev/null 2>&1; command -v ddcutil >/dev/null 2>&1 && ddcutil setvcp 10 " + val + " --noverify >/dev/null 2>&1 &"]);
        }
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
                                text: "Поиск настроек"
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
                        label: "Закрыть"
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
                        // 1. ОСТРОВ И ПАНЕЛЬ (island)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "island"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Компактный индикатор"
                                Item {
                                    width: parent.width
                                    height: Theme.px(48)
                                    Row {
                                        anchors.fill: parent
                                        anchors.margins: Theme.px(9)
                                        spacing: Theme.px(6)
                                        Repeater {
                                            model: [
                                                { id: "weather", name: "Погода", icon: "cloud" },
                                                { id: "cpu",     name: "CPU / Темп", icon: "memory" },
                                                { id: "net",     name: "Сеть LAN", icon: "swap_vert" },
                                                { id: "none",    name: "Скрыть", icon: "visibility_off" }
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
                                title: "Поведение и OSD"
                                ToggleRow {
                                    label: "Секунды на часах (HH:MM:SS)"
                                    checked: IslandPrefs.showSeconds
                                    onToggled: IslandPrefs.toggleSeconds()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Авто-сворачивание при уходе курсора"
                                    checked: IslandPrefs.autoCollapse
                                    onToggled: IslandPrefs.toggleAutoCollapse()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Скрывать остров в полноэкранных играх"
                                    checked: IslandPrefs.hideInGames
                                    onToggled: IslandPrefs.toggleHideInGames()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Показывать OSD в играх"
                                    checked: IslandPrefs.showOsdInGames
                                    onToggled: IslandPrefs.toggleShowOsdInGames()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "OSD громкости"
                                    checked: IslandPrefs.showVolumeOsd
                                    onToggled: IslandPrefs.toggleVolumeOsd()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "OSD переключения раскладки"
                                    checked: IslandPrefs.showLayoutOsd
                                    onToggled: IslandPrefs.toggleLayoutOsd()
                                }
                            }

                            SettingsGroup {
                                title: "Live Activity"
                                ToggleRow {
                                    label: "Включить Live Activity"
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
                                            label: "Внутри острова (Inline)"
                                            iconName: "splitscreen_left"
                                            active: IslandPrefs.liveActivityStyle === "inline"
                                            onClicked: IslandPrefs.setLiveActivityStyle("inline")
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(6)) / 2
                                            label: "Отдельный круг (Duo)"
                                            iconName: "hdr_strong"
                                            active: IslandPrefs.liveActivityStyle === "duo"
                                            onClicked: IslandPrefs.setLiveActivityStyle("duo")
                                        }
                                    }
                                }
                                RowDivider {}
                                Repeater {
                                    model: [
                                        { key: "liveMediaEnabled",     name: "Медиа и аудио-спектр" },
                                        { key: "liveMediaShowTitle",   name: "Название трека в крыле" },
                                        { key: "liveClipboardPulse",   name: "OSD буфера обмена" },
                                        { key: "liveClipboardPreview", name: "Превью буфера обмена" },
                                        { key: "liveMicPrivacy",       name: "Индикатор микрофона" },
                                        { key: "liveThermalAlert",     name: "Нагрузка / Температура" },
                                        { key: "liveSystemModes",      name: "Системные режимы" },
                                        { key: "liveAudioMuted",       name: "Индикатор без звука" },
                                        { key: "liveCapsLock",         name: "OSD Caps Lock" },
                                        { key: "liveTrackOsd",         name: "OSD смены трека" },
                                        { key: "liveModeOsd",          name: "OSD режимов" },
                                        { key: "liveGamepadOsd",       name: "OSD геймпада" },
                                        { key: "liveAmbientGlow",      name: "Подсветка краёв (Ambient Glow)" }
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
                        // 2. ВНЕШНИЙ ВИД И ОБОИ (appearance)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "appearance"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                ActionRow {
                                    label: "Обои рабочего стола"
                                    actionText: "Выбрать..."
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
                                                    source: Wallpapers.fileUrl(modelData)
                                                    fillMode: Image.PreserveAspectCrop
                                                    asynchronous: true
                                                    sourceSize: Qt.size(200, 120)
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
                                            label: "Папка обоев"
                                            iconName: "folder_open"
                                            onClicked: Wallpapers.pickFolderDialog()
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(6)) / 2
                                            label: "Случайные обои"
                                            iconName: "shuffle"
                                            onClicked: Wallpapers.pickRandom()
                                        }
                                    }
                                }
                            }

                            SettingsGroup {
                                title: "Акцент"
                                Item {
                                    width: parent.width
                                    height: Theme.px(48)
                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.px(14)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "Монохромный и акцентные оттенки"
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
                                title: "Типографика и масштаб (система и остров)"
                                SliderRow {
                                    label: "Размер шрифта"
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
                                    label: "Масштаб интерфейса"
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
                                        text: "Шрифт системы и интерфейса"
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
                                title: "Курсор"
                                SliderRow {
                                    label: "Размер курсора (" + HyprConf.cursorTheme + ")"
                                    valueText: HyprConf.cursorSize + " px"
                                    minVal: 16; maxVal: 48; stepSize: 4; tickCount: 9
                                    currentVal: HyprConf.cursorSize
                                    onValueMoved: v => HyprConf.applyCursor(HyprConf.cursorTheme, Math.round(v))
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 3. МОНИТОРЫ И ЭКРАН (monitors)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "monitors"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Яркость и ночной свет"
                                SliderRow {
                                    label: "Яркость экрана"
                                    valueText: Math.round(win.brightness * 100) + "%"
                                    minVal: 0.05; maxVal: 1.0; stepSize: 0.05; tickCount: 10
                                    currentVal: win.brightness
                                    onValueMoved: v => { win.brightness = v; brightDebounce.restart(); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Ночной свет (Night Light)"
                                    sublabel: "Тёплый оттенок через hyprsunset"
                                    checked: SysToggles.nightLight
                                    onToggled: SysToggles.toggleNightLight()
                                }
                                RowDivider { visible: SysToggles.nightLight }
                                SliderRow {
                                    visible: SysToggles.nightLight
                                    label: "Цветовая температура"
                                    valueText: SysToggles.nightTemp + " K"
                                    minVal: 2500; maxVal: 6500; stepSize: 100; tickCount: 9
                                    currentVal: SysToggles.nightTemp
                                    onValueMoved: v => SysToggles.setNightTemp(v)
                                }
                            }

                            SettingsGroup {
                                title: "Мониторы"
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
                                                return m.description + "  (" + m.x + "x" + m.y + ")" + (caps.length ? "  •  " + caps.join(" / ") : "");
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
                                title: "Адаптивная синхронизация VRR (" + (win.selectedMon ? win.selectedMon.name : "") + ")"
                                Item {
                                    width: parent.width
                                    height: Theme.px(48)
                                    Row {
                                        anchors.fill: parent
                                        anchors.margins: Theme.px(9)
                                        spacing: Theme.px(6)
                                        PillButton {
                                            width: (parent.width - Theme.px(12)) / 3
                                            label: "Выкл"
                                            active: win.hdrVrr === 0
                                            onClicked: { win.hdrVrr = 0; win.commitMonitor({ vrr: 0 }, true); }
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(12)) / 3
                                            label: "Всегда"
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
                                title: "HDR и глубина цвета (" + (win.selectedMon ? win.selectedMon.name : "") + ")"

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
                                            text: "Цветовой профиль (cm)"
                                            color: win.textPrimary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fpx(12)
                                        }
                                        Row {
                                            width: parent.width
                                            spacing: Theme.px(5)
                                            Repeater {
                                                model: [
                                                    { id: "srgb",    name: "sRGB" },
                                                    { id: "wide",    name: "Wide" },
                                                    { id: "edid",    name: "EDID" },
                                                    { id: "hdr",     name: "HDR" },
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
                                        text: "Глубина цвета (bitdepth)"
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
                                        label: "Яркость SDR в HDR (sdrbrightness)"
                                        valueText: win.hdrSdrBrightness.toFixed(2)
                                        minVal: 0.2; maxVal: 2.0; stepSize: 0.05; tickCount: 10
                                        currentVal: win.hdrSdrBrightness
                                        onValueMoved: v => { win.hdrSdrBrightness = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Насыщенность SDR (sdrsaturation)"
                                        valueText: win.hdrSdrSaturation.toFixed(2)
                                        minVal: 0.5; maxVal: 1.5; stepSize: 0.05; tickCount: 11
                                        currentVal: win.hdrSdrSaturation
                                        onValueMoved: v => { win.hdrSdrSaturation = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Мин. яркость SDR (sdr_min_luminance)"
                                        valueText: win.hdrSdrMinLum.toFixed(2) + " nit"
                                        minVal: 0.0; maxVal: 0.5; stepSize: 0.01; tickCount: 11
                                        currentVal: win.hdrSdrMinLum
                                        onValueMoved: v => { win.hdrSdrMinLum = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Макс. яркость SDR (sdr_max_luminance)"
                                        valueText: win.hdrSdrMaxLum + " nit"
                                        minVal: 80; maxVal: 600; stepSize: 10; tickCount: 11
                                        currentVal: win.hdrSdrMaxLum
                                        onValueMoved: v => { win.hdrSdrMaxLum = Math.round(v); win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Мин. яркость HDR (min_luminance)"
                                        valueText: win.hdrMinLum.toFixed(2) + " nit"
                                        minVal: 0.0; maxVal: 0.5; stepSize: 0.01; tickCount: 11
                                        currentVal: win.hdrMinLum
                                        onValueMoved: v => { win.hdrMinLum = Math.round(v * 100) / 100; win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Пиковая яркость HDR (max_luminance)"
                                        valueText: win.hdrMaxLum + " nit"
                                        minVal: 200; maxVal: 1600; stepSize: 50; tickCount: 8
                                        currentVal: win.hdrMaxLum
                                        onValueMoved: v => { win.hdrMaxLum = Math.round(v); win.commitMonitor({}, false); }
                                    }
                                    RowDivider {}
                                    SliderRow {
                                        label: "Средняя яркость HDR (max_avg_luminance)"
                                        valueText: win.hdrMaxAvgLum + " nit"
                                        minVal: 100; maxVal: 1000; stepSize: 25; tickCount: 10
                                        currentVal: win.hdrMaxAvgLum
                                        onValueMoved: v => { win.hdrMaxAvgLum = Math.round(v); win.commitMonitor({}, false); }
                                    }
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 4. ОКНА И РАСКЛАДКА (hypr_windows)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "hypr_windows"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Раскладка Hyprland"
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
                                title: "Отступы и рамки"
                                SliderRow {
                                    label: "Внутренние отступы (gaps_in)"
                                    valueText: HyprConf.gapsIn + " px"
                                    minVal: 0; maxVal: 40; stepSize: 1; tickCount: 9
                                    currentVal: HyprConf.gapsIn
                                    onValueMoved: v => { HyprConf.gapsIn = Math.round(v); HyprConf.setOption("general:gaps_in", HyprConf.gapsIn, "windowGapsIn"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Внешние отступы (gaps_out)"
                                    valueText: HyprConf.gapsOut + " px"
                                    minVal: 0; maxVal: 60; stepSize: 1; tickCount: 7
                                    currentVal: HyprConf.gapsOut
                                    onValueMoved: v => { HyprConf.gapsOut = Math.round(v); HyprConf.setOption("general:gaps_out", HyprConf.gapsOut, "windowGapsOut"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Отступ воркспейсов (gaps_workspaces)"
                                    valueText: HyprConf.gapsWorkspaces + " px"
                                    minVal: 0; maxVal: 60; stepSize: 2; tickCount: 7
                                    currentVal: HyprConf.gapsWorkspaces
                                    onValueMoved: v => { HyprConf.gapsWorkspaces = Math.round(v); HyprConf.setOption("general:gaps_workspaces", HyprConf.gapsWorkspaces, "workspaceGaps"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Толщина рамки (border_size)"
                                    valueText: HyprConf.borderSize + " px"
                                    minVal: 0; maxVal: 8; stepSize: 1; tickCount: 9
                                    currentVal: HyprConf.borderSize
                                    onValueMoved: v => { HyprConf.borderSize = Math.round(v); HyprConf.setOption("general:border_size", HyprConf.borderSize, "windowBorderSize"); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Разрешить Tearing (allow_tearing)"
                                    checked: HyprConf.allowTearing
                                    onToggled: { HyprConf.allowTearing = !HyprConf.allowTearing; HyprConf.setOption("general:allow_tearing", HyprConf.allowTearing); }
                                }
                            }

                            SettingsGroup {
                                title: "Scrolling и Dwindle"
                                SliderRow {
                                    label: "Ширина колонки Scrolling"
                                    valueText: Math.round(HyprConf.scrollingColumnWidth * 100) + "%"
                                    minVal: 0.25; maxVal: 1.0; stepSize: 0.05; tickCount: 8
                                    currentVal: HyprConf.scrollingColumnWidth
                                    onValueMoved: v => { HyprConf.scrollingColumnWidth = Math.round(v * 100) / 100; HyprConf.setOption("scrolling:column_width", HyprConf.scrollingColumnWidth); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Scrolling: следовать за фокусом"
                                    checked: HyprConf.scrollingFollowFocus
                                    onToggled: { HyprConf.scrollingFollowFocus = !HyprConf.scrollingFollowFocus; HyprConf.setOption("scrolling:follow_focus", HyprConf.scrollingFollowFocus); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Dwindle: сохранять сплит (preserve_split)"
                                    checked: HyprConf.dwindlePreserveSplit
                                    onToggled: { HyprConf.dwindlePreserveSplit = !HyprConf.dwindlePreserveSplit; HyprConf.setOption("dwindle:preserve_split", HyprConf.dwindlePreserveSplit); }
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 5. ДЕКОР И ЭФФЕКТЫ (hypr_decor)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "hypr_decor"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Форма и прозрачность"
                                SliderRow {
                                    label: "Скругление углов (rounding)"
                                    valueText: HyprConf.rounding + " px"
                                    minVal: 0; maxVal: 36; stepSize: 1; tickCount: 10
                                    currentVal: HyprConf.rounding
                                    onValueMoved: v => { HyprConf.rounding = Math.round(v); HyprConf.setOption("decoration:rounding", HyprConf.rounding, "windowRounding"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Прозрачность активного окна"
                                    valueText: Math.round(HyprConf.activeOpacity * 100) + "%"
                                    minVal: 0.5; maxVal: 1.0; stepSize: 0.05; tickCount: 11
                                    currentVal: HyprConf.activeOpacity
                                    onValueMoved: v => { HyprConf.activeOpacity = Math.round(v * 100) / 100; HyprConf.setOption("decoration:active_opacity", HyprConf.activeOpacity); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Прозрачность неактивного окна"
                                    valueText: Math.round(HyprConf.inactiveOpacity * 100) + "%"
                                    minVal: 0.5; maxVal: 1.0; stepSize: 0.05; tickCount: 11
                                    currentVal: HyprConf.inactiveOpacity
                                    onValueMoved: v => { HyprConf.inactiveOpacity = Math.round(v * 100) / 100; HyprConf.setOption("decoration:inactive_opacity", HyprConf.inactiveOpacity); }
                                }
                            }

                            SettingsGroup {
                                title: "Размытие (Blur)"
                                ToggleRow {
                                    label: "Включить Blur"
                                    checked: HyprConf.blurEnabled
                                    onToggled: { HyprConf.blurEnabled = !HyprConf.blurEnabled; HyprConf.setOption("decoration:blur:enabled", HyprConf.blurEnabled, "blurEnabled"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Радиус размытия (size)"
                                    valueText: HyprConf.blurSize + " px"
                                    minVal: 1; maxVal: 20; stepSize: 1; tickCount: 10
                                    currentVal: HyprConf.blurSize
                                    onValueMoved: v => { HyprConf.blurSize = Math.round(v); HyprConf.setOption("decoration:blur:size", HyprConf.blurSize, "blurSize"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Проходы (passes)"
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
                                    label: "Размытие всплывающих меню (popups)"
                                    checked: HyprConf.blurPopups
                                    onToggled: { HyprConf.blurPopups = !HyprConf.blurPopups; HyprConf.setOption("decoration:blur:popups", HyprConf.blurPopups, "blurPopups"); }
                                }
                            }

                            SettingsGroup {
                                title: "Тени (Shadow)"
                                ToggleRow {
                                    label: "Включить тени"
                                    checked: HyprConf.shadowEnabled
                                    onToggled: { HyprConf.shadowEnabled = !HyprConf.shadowEnabled; HyprConf.setOption("decoration:shadow:enabled", HyprConf.shadowEnabled, "shadowEnabled"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Радиус тени (range)"
                                    valueText: HyprConf.shadowRange + " px"
                                    minVal: 0; maxVal: 50; stepSize: 1; tickCount: 11
                                    currentVal: HyprConf.shadowRange
                                    onValueMoved: v => { HyprConf.shadowRange = Math.round(v); HyprConf.setOption("decoration:shadow:range", HyprConf.shadowRange, "shadowRange"); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Мягкость (render_power)"
                                    valueText: String(HyprConf.shadowRenderPower)
                                    minVal: 1; maxVal: 4; stepSize: 1; tickCount: 4
                                    currentVal: HyprConf.shadowRenderPower
                                    onValueMoved: v => { HyprConf.shadowRenderPower = Math.round(v); HyprConf.setOption("decoration:shadow:render_power", HyprConf.shadowRenderPower, "shadowRenderPower"); }
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 6. АНИМАЦИИ И РЕНДЕР (hypr_anim)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "hypr_anim"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Движение и режимы"
                                ToggleRow {
                                    label: "Режим игры (Game Mode)"
                                    sublabel: "Отключает анимации, блюр и отступы"
                                    checked: SysToggles.gameMode
                                    onToggled: SysToggles.toggleGameMode()
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Анимации Hyprland"
                                    checked: HyprConf.animationsEnabled
                                    onToggled: { HyprConf.animationsEnabled = !HyprConf.animationsEnabled; HyprConf.setOption("animations:enabled", HyprConf.animationsEnabled); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Анимация ручного ресайза"
                                    checked: HyprConf.animateManualResizes
                                    onToggled: { HyprConf.animateManualResizes = !HyprConf.animateManualResizes; HyprConf.setOption("misc:animate_manual_resizes", HyprConf.animateManualResizes); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Анимация перетаскивания мышью"
                                    checked: HyprConf.animateMouseDragging
                                    onToggled: { HyprConf.animateMouseDragging = !HyprConf.animateMouseDragging; HyprConf.setOption("misc:animate_mouse_windowdragging", HyprConf.animateMouseDragging); }
                                }
                            }

                            SettingsGroup {
                                title: "Рендер и DPMS"
                                Item {
                                    width: parent.width
                                    height: Theme.px(48)
                                    Row {
                                        anchors.fill: parent
                                        anchors.margins: Theme.px(9)
                                        spacing: Theme.px(6)
                                        Repeater {
                                            model: [
                                                { val: 0, name: "VRR: Выкл" },
                                                { val: 1, name: "VRR: Всегда" },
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
                                    label: "Отключить аппаратный курсор"
                                    checked: HyprConf.noHardwareCursors
                                    onToggled: { HyprConf.noHardwareCursors = !HyprConf.noHardwareCursors; HyprConf.setOption("cursor:no_hardware_cursors", HyprConf.noHardwareCursors); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Пробуждать экран движением мыши"
                                    checked: HyprConf.mouseMoveDpms
                                    onToggled: { HyprConf.mouseMoveDpms = !HyprConf.mouseMoveDpms; HyprConf.setOption("misc:mouse_move_enables_dpms", HyprConf.mouseMoveDpms); }
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 7. ВВОД И УСТРОЙСТВА (input)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "input"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Клавиатура (" + (Keyboard.layout || "—") + ")"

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
                                                text: "Раскладки (kb_layout)"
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
                                                    onEditingFinished: {
                                                        const v = text.trim();
                                                        if (v) HyprConf.setKeyboardConfig(v, HyprConf.kbOptions);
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
                                                text: "Бинд переключения раскладки"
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
                                                    onEditingFinished: HyprConf.setKeyboardConfig(HyprConf.kbLayout, text.trim())
                                                }
                                            }
                                        }
                                        Row {
                                            width: parent.width
                                            spacing: Theme.px(5)
                                            Repeater {
                                                model: [
                                                    { opt: "grp:alt_shift_toggle",  name: "Alt+Shift" },
                                                    { opt: "grp:ctrl_shift_toggle", name: "Ctrl+Shift" },
                                                    { opt: "grp:win_space_toggle",  name: "Win+Space" },
                                                    { opt: "grp:caps_toggle",       name: "Caps Lock" },
                                                    { opt: "grp:shifts_toggle",     name: "Shift+Shift" }
                                                ]
                                                PillButton {
                                                    required property var modelData
                                                    height: Theme.px(26)
                                                    width: (parent.width - Theme.px(20)) / 5
                                                    label: modelData.name
                                                    active: (HyprConf.kbOptions || "").indexOf(modelData.opt) !== -1
                                                    onClicked: HyprConf.setKeyboardConfig(HyprConf.kbLayout, modelData.opt)
                                                }
                                            }
                                        }
                                    }
                                }
                                RowDivider {}

                                SliderRow {
                                    label: "Задержка повтора (repeat_delay)"
                                    valueText: HyprConf.repeatDelay + " ms"
                                    minVal: 150; maxVal: 600; stepSize: 25; tickCount: 10
                                    currentVal: HyprConf.repeatDelay
                                    onValueMoved: v => { HyprConf.repeatDelay = Math.round(v); HyprConf.setOption("input:repeat_delay", HyprConf.repeatDelay); }
                                }
                                RowDivider {}
                                SliderRow {
                                    label: "Скорость повтора (repeat_rate)"
                                    valueText: HyprConf.repeatRate + " /s"
                                    minVal: 10; maxVal: 80; stepSize: 5; tickCount: 8
                                    currentVal: HyprConf.repeatRate
                                    onValueMoved: v => { HyprConf.repeatRate = Math.round(v); HyprConf.setOption("input:repeat_rate", HyprConf.repeatRate); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "NumLock включён по умолчанию"
                                    checked: HyprConf.numlockByDefault
                                    onToggled: { HyprConf.numlockByDefault = !HyprConf.numlockByDefault; HyprConf.setOption("input:numlock_by_default", HyprConf.numlockByDefault); }
                                }
                            }

                            SettingsGroup {
                                title: "Мышь и тачпад"
                                SliderRow {
                                    label: "Чувствительность мыши"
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
                                            label: "Flat (без ускорения)"
                                            active: HyprConf.accelProfile === "flat"
                                            onClicked: { HyprConf.accelProfile = "flat"; HyprConf.setOption("input:accel_profile", "flat"); }
                                        }
                                    }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Natural Scroll (мышь)"
                                    checked: HyprConf.naturalScroll
                                    onToggled: { HyprConf.naturalScroll = !HyprConf.naturalScroll; HyprConf.setOption("input:natural_scroll", HyprConf.naturalScroll); }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Natural Scroll (тачпад)"
                                    checked: HyprConf.touchpadNaturalScroll
                                    onToggled: { HyprConf.touchpadNaturalScroll = !HyprConf.touchpadNaturalScroll; HyprConf.setOption("input:touchpad:natural_scroll", HyprConf.touchpadNaturalScroll); }
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 8. ПРИЛОЖЕНИЯ И ХОТКЕИ (keybinds_apps)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "keybinds_apps"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Приложения по умолчанию (variables.lua)"
                                Repeater {
                                    model: [
                                        { label: "Терминал", key: "terminal", val: HyprConf.appTerminal },
                                        { label: "Браузер", key: "browser", val: HyprConf.appBrowser },
                                        { label: "Редактор кода", key: "editor", val: HyprConf.appEditor },
                                        { label: "Файловый менеджер", key: "fileExplorer", val: HyprConf.appFileExplorer },
                                        { label: "Аудио микшер", key: "audioSettings", val: HyprConf.appAudioSettings }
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
                                                border.color: win.borderControl
                                                TextInput {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: Theme.px(10)
                                                    anchors.rightMargin: Theme.px(10)
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    text: modelData.val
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
                                title: "Горячие клавиши (" + HyprConf.binds.length + ")"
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
                                                    text: "Поиск по действию или клавише..."
                                                    color: win.textMuted
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fpx(11)
                                                }
                                            }
                                        }
                                        PillButton {
                                            width: Theme.px(110)
                                            height: parent.height
                                            label: win.showAddBind ? "Отмена" : "+ Добавить"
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
                                                            text: "Команда (напр. foot или firefox)"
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
                                                label: "Сохранить новый хоткей"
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
                                                model: ["Все", "Остров", "Пользовательские", "Окна", "Воркспейсы", "Приложения", "Скриншоты", "Система"]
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
                                                if (cat !== "Все" && b.category !== cat) return false;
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
                                                        text: modelData.label || ""
                                                        color: win.textPrimary
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fpx(12)
                                                        elide: Text.ElideRight
                                                        width: parent.width
                                                    }
                                                    Text {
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
                        // 9. ЗВУК И ЗАПИСЬ ЭКРАНА (audio_media)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "audio_media"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Аудиовыход и микрофон"
                                SliderRow {
                                    label: Audio.sinkName || "Аудиовыход"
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
                                            label: Audio.muted ? "Звук выкл" : "Звук вкл"
                                            iconName: Audio.muted ? "volume_off" : "volume_up"
                                            active: Audio.muted
                                            onClicked: Audio.toggleMute()
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(12)) / 3
                                            label: Audio.micMuted ? "Микрофон выкл" : "Микрофон вкл"
                                            iconName: Audio.micMuted ? "mic_off" : "mic"
                                            active: Audio.micMuted
                                            onClicked: Audio.toggleMic()
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(12)) / 3
                                            label: "Сменить выход"
                                            iconName: "swap_horiz"
                                            onClicked: Audio.cycleSink()
                                        }
                                    }
                                }
                            }

                            SettingsGroup {
                                title: "Запись экрана"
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
                                            label: "Кодек: " + Recorder.codec.toUpperCase()
                                            onClicked: {
                                                const opts = ["auto", "hevc", "h264"];
                                                Recorder.codec = opts[(opts.indexOf(Recorder.codec) + 1) % opts.length];
                                            }
                                        }
                                        PillButton {
                                            width: (parent.width - Theme.px(12)) / 3
                                            label: "Таймер: " + IslandPrefs.recCountdown + "с"
                                            onClicked: IslandPrefs.cycleRecCountdown()
                                        }
                                    }
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Записывать системный звук"
                                    checked: Recorder.audioDesktop
                                    onToggled: Recorder.audioDesktop = !Recorder.audioDesktop
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Записывать микрофон"
                                    checked: Recorder.audioMic
                                    onToggled: Recorder.audioMic = !Recorder.audioMic
                                }
                                RowDivider {}
                                ToggleRow {
                                    label: "Показывать курсор на записи"
                                    checked: Recorder.showCursor
                                    onToggled: Recorder.showCursor = !Recorder.showCursor
                                }
                            }
                        }

                        // ═══════════════════════════════════════════════════════
                        // 10. О СИСТЕМЕ (system)
                        // ═══════════════════════════════════════════════════════
                        Column {
                            visible: win.activeCat === "system"
                            width: parent.width
                            spacing: Theme.px(16)

                            SettingsGroup {
                                title: "Система"
                                Item {
                                    width: parent.width
                                    height: Theme.px(42)
                                    Text {
                                        anchors.left: parent.left; anchors.leftMargin: Theme.px(14)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "Пользователь"
                                        color: win.textPrimary; font.family: Theme.fontFamily; font.pixelSize: Theme.fpx(12)
                                    }
                                    Text {
                                        anchors.right: parent.right; anchors.rightMargin: Theme.px(14)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: (Quickshell.env("USER") || "user") + " @ " + (Quickshell.env("HOSTNAME") || "linux")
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
                                        text: "Hyprland / Аптайм"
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
                                        text: "Ресурсы"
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
                                title: "Обслуживание"
                                ActionRow {
                                    label: "Обновить статус Hyprland"
                                    actionText: "Обновить"
                                    onTriggered: HyprConf.refreshAll()
                                }
                                RowDivider {}
                                ActionRow {
                                    label: "Сбросить настройки острова"
                                    actionText: "Сбросить"
                                    onTriggered: IslandPrefs.resetDefaults()
                                }
                                RowDivider {}
                                ActionRow {
                                    label: "Сбросить оверрайды Hyprland"
                                    actionText: "Сбросить"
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
                                title: "Найденные настройки (" + win.searchResults.length + ")"

                                Item {
                                    visible: win.searchResults.length === 0
                                    width: parent.width
                                    height: Theme.px(80)
                                    Text {
                                        anchors.centerIn: parent
                                        text: "Ничего не найдено по запросу «" + win.searchQuery.trim() + "»"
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
                                                        text: srDelegate.modelData.catName + "  •  " + srDelegate.modelData.sub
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
                        text: "Выбор шрифта и размера"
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
                            text: IslandPrefs.fontFamily + "  •  " + IslandPrefs.fontSize + " px"
                            color: win.textMuted
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fpx(10)
                        }
                        Text {
                            text: "AaBbCc АаБбВв — 0123456789"
                            color: win.textPrimary
                            font.family: IslandPrefs.fontFamily
                            font.pixelSize: Theme.fpx(15)
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            width: parent.width
                        }
                        Text {
                            text: "Съешь же ещё этих мягких французских булок, да выпей чаю. The quick brown fox jumps."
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
                        label: "Размер шрифта"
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
                                text: "Поиск шрифта..."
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
                                    text: "AaBb АаБб 123"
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
                    label: "Готово"
                    active: true
                    onClicked: win.fontPickerExpanded = false
                }
            }
        }
    }
}
