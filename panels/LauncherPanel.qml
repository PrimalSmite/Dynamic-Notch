import QtQuick
import Quickshell
import Quickshell.Widgets
import qs.services
import qs.components

// Application launcher panel with integrated engineering calculator and calculation history.
FocusScope {
    id: root
    property var host: null
    property bool wantsKeyboard: true
    property bool wantsTextInput: true
    property string query: ""
    property int selectedIndex: 0
    property bool showHistory: false
    property int historyIndex: 0
    property bool filesOnly: false
    property bool showHidden: false
    property bool dragHovering: false
    property int dragCount: 0
    property string confirmDeleteId: ""

    Timer {
        id: confirmDeleteTimer
        interval: 3000
        repeat: false
        onTriggered: root.confirmDeleteId = ""
    }

    function armConfirmDelete(id) {
        confirmDeleteId = id;
        confirmDeleteTimer.restart();
    }

    implicitWidth: Theme.px(410)
    implicitHeight: col.implicitHeight

    readonly property var calcResult: Calculator.evaluate(root.query)
    readonly property string _trimmedQuery: root.query.trim()
    readonly property bool hasExtPattern: /^\*\.[a-zA-Z0-9_.-]+$/.test(_trimmedQuery)
    readonly property bool hasFilePrefix: /^f\s+/i.test(_trimmedQuery) || _trimmedQuery.indexOf("/") === 0 || hasExtPattern
    readonly property bool isFileMode: filesOnly || hasFilePrefix
    readonly property string effectiveFileQuery: {
        if (/^f\s+/i.test(_trimmedQuery)) return _trimmedQuery.replace(/^f\s+/i, "").trim();
        if (_trimmedQuery.indexOf("/") === 0) return _trimmedQuery.slice(1).trim();
        return _trimmedQuery;
    }
    readonly property bool fileSearchActive: !showHistory && !calcResult.valid && (
        hasExtPattern || effectiveFileQuery.length >= (isFileMode ? 1 : 2)
    )

    function _syncFileSearch() {
        if (root.fileSearchActive) {
            FileSearch.search(root.effectiveFileQuery, root.isFileMode ? 25 : 10);
        } else {
            FileSearch.clear();
        }
    }

    function focusInput() {
        searchInput.forceActiveFocus();
        focusTimer.restart();
    }

    onVisibleChanged: {
        if (visible) {
            searchInput.text = "";
            selectedIndex = 0;
            historyIndex = 0;
            showHistory = false;
            filesOnly = false;
            showHidden = false;
            dragHovering = false;
            dragCount = 0;
            confirmDeleteId = "";
            confirmDeleteTimer.stop();
            FileSearch.clear();
            list.positionViewAtBeginning();
            searchInput.forceActiveFocus();
            focusTimer.restart();
        } else {
            FileSearch.clear();
        }
    }

    Component.onCompleted: {
        searchInput.forceActiveFocus();
        focusTimer.restart();
    }

    Timer {
        id: focusTimer
        interval: 35
        onTriggered: searchInput.forceActiveFocus()
    }

    readonly property var defaultSortedApps: {
        const all = Apps.allEntries.slice();
        all.sort((a, b) => {
            const sa = Apps.score(a);
            const sb = Apps.score(b);
            if (sb !== sa) return sb - sa;
            return (a.name || "").localeCompare(b.name || "");
        });
        return all;
    }

    readonly property var settingsAppEntry: ({
        id: "dynamic-notch-settings",
        name: "System & Hyprland Settings",
        genericName: "System, Island & Hyprland Settings",
        icon: "preferences-system",
        execute: function() { HyprConf.openWindow("island"); }
    })

    readonly property var filtered: {
        const q = query.trim().toLowerCase();
        if (q === "") return defaultSortedApps.slice(0, 39).concat([settingsAppEntry]);

        const all = Apps.allEntries;
        const matches = [];
        const settingsKw = "system hyprland settings island monitors display audio keybinds";
        if (settingsKw.indexOf(q) >= 0) {
            matches.push({ entry: settingsAppEntry, starts: 1, score: 9999 });
        }
        for (let i = 0; i < all.length; i++) {
            const e = all[i];
            const name = (e.name || "").toLowerCase();
            const gen = (e.genericName || "").toLowerCase();
            const id = (e.id || "").toLowerCase();
            if (name.indexOf(q) >= 0 || gen.indexOf(q) >= 0 || id.indexOf(q) >= 0) {
                matches.push({
                    entry: e,
                    starts: name.startsWith(q) ? 1 : 0,
                    score: Apps.score(e)
                });
            }
        }
        matches.sort((a, b) => {
            if (b.starts !== a.starts) return b.starts - a.starts;
            return b.score - a.score;
        });
        const res = [];
        const limit = Math.min(40, matches.length);
        for (let i = 0; i < limit; i++) res.push(matches[i].entry);
        return res;
    }

    readonly property var items: {
        const res = [];
        if (!root.isFileMode) {
            const apps = root.filtered;
            for (let i = 0; i < apps.length; i++) {
                res.push({ kind: "app", entry: apps[i] });
            }
        }
        if (root.fileSearchActive) {
            const files = FileSearch.results;
            if (!root.isFileMode && (files.length > 0 || FileSearch.searching)) {
                res.push({ kind: "header", title: "FILES", loading: FileSearch.searching });
            }
            for (let i = 0; i < files.length; i++) {
                res.push({ kind: "file", file: files[i] });
            }
        }
        return res;
    }

    function firstSelectableIndex() {
        for (let i = 0; i < root.items.length; i++) {
            if (root.items[i].kind !== "header") return i;
        }
        return -1;
    }

    function moveSelection(delta) {
        const len = root.items.length;
        if (len === 0) return;
        const minIdx = root.calcResult.valid ? -1 : 0;
        let next = root.selectedIndex + delta;
        if (next < minIdx) next = minIdx;
        if (next >= len) next = len - 1;
        while (next >= 0 && next < len && root.items[next].kind === "header") {
            next += delta > 0 ? 1 : -1;
        }
        if (next >= len) return;
        if (next < 0) {
            if (root.calcResult.valid) root.selectedIndex = -1;
            return;
        }
        root.selectedIndex = next;
        list.positionViewAtIndex(root.selectedIndex, ListView.Contain);
    }

    function triggerPrimaryAction(openFolder) {
        // If history is open and there is no active calculation — copy the selected history item
        if (root.showHistory && !root.calcResult.valid && Calculator.history.length > 0) {
            const hIdx = Math.max(0, Math.min(Calculator.history.length - 1, root.historyIndex));
            const item = Calculator.history[hIdx];
            Calculator.copyText(item.result);
            return;
        }
        // If a math expression is active (and user has not navigated down to the app list)
        if (root.calcResult.valid && (root.items.length === 0 || root.selectedIndex === -1)) {
            Calculator.recordAndCopy(root.calcResult.expr, root.calcResult.formatted);
            return;
        }
        if (root.items.length === 0) return;
        let idx = Math.max(0, Math.min(root.items.length - 1, root.selectedIndex));
        if (root.items[idx].kind === "header") {
            idx = firstSelectableIndex();
            if (idx < 0) return;
        }
        const selected = root.items[idx];
        if (selected.kind === "file") {
            if (openFolder) FileSearch.openFolder(selected.file);
            else FileSearch.open(selected.file.path);
            if (root.host) root.host.collapse();
            return;
        }
        Apps.launch(selected.entry);
        if (root.host) root.host.collapse();
    }

    Column {
        id: col
        width: parent.width
        spacing: Theme.px(8)

        // ───────── Search bar / Expression input ─────────
        Item {
            width: parent.width
            height: Theme.px(36)

            Icon {
                id: sIcon
                anchors.left: parent.left
                anchors.leftMargin: Theme.px(6)
                anchors.verticalCenter: parent.verticalCenter
                name: (root.calcResult.valid || root.showHistory) ? "calculate"
                    : (root.isFileMode ? "folder_open" : "search")
                size: Theme.px(17)
                color: (root.calcResult.valid || root.showHistory) ? Theme.orange
                     : (root.isFileMode ? Theme.blue : Theme.text2)
                Behavior on color { ColorAnimation { duration: 140 } }
            }

            TextInput {
                id: searchInput
                anchors.left: sIcon.right
                anchors.right: rightBarBtns.left
                anchors.leftMargin: Theme.px(10)
                anchors.rightMargin: Theme.px(8)
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(13)
                selectionColor: Theme.blue
                cursorDelegate: Caret {}
                clip: true
                focus: true
                onTextChanged: {
                    root.query = text;
                    // When an expression is calculated, default focus is on the calculator card (-1)
                    const ev = Calculator.evaluate(text);
                    root.selectedIndex = ev.valid ? -1 : 0;
                    root._syncFileSearch();
                    list.positionViewAtBeginning();
                }
                Keys.onReturnPressed: event => root.triggerPrimaryAction((event.modifiers & Qt.ControlModifier) !== 0)
                Keys.onEnterPressed: event => root.triggerPrimaryAction((event.modifiers & Qt.ControlModifier) !== 0)
                Keys.onPressed: event => {
                    const ctrlOrAlt = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier)) !== 0;
                    if (ctrlOrAlt && event.key === Qt.Key_H) {
                        root.showHistory = !root.showHistory;
                        root.historyIndex = 0;
                        root._syncFileSearch();
                        event.accepted = true;
                        return;
                    }
                    if ((event.modifiers & Qt.ControlModifier) !== 0 && event.key === Qt.Key_F) {
                        root.filesOnly = !root.filesOnly;
                        root.showHistory = false;
                        root.selectedIndex = 0;
                        root._syncFileSearch();
                        event.accepted = true;
                        return;
                    }
                }
                Keys.onDownPressed: {
                    if (root.showHistory && Calculator.history.length > 0 && !root.calcResult.valid) {
                        root.historyIndex = Math.min(Calculator.history.length - 1, root.historyIndex + 1);
                        historyList.positionViewAtIndex(root.historyIndex, ListView.Contain);
                        return;
                    }
                    root.moveSelection(1);
                }
                Keys.onUpPressed: {
                    if (root.showHistory && Calculator.history.length > 0 && !root.calcResult.valid) {
                        root.historyIndex = Math.max(0, root.historyIndex - 1);
                        historyList.positionViewAtIndex(root.historyIndex, ListView.Contain);
                        return;
                    }
                    root.moveSelection(-1);
                }
                Keys.onEscapePressed: event => {
                    if (root.showHidden) {
                        root.showHidden = false;
                        event.accepted = true;
                        return;
                    }
                    if (root.showHistory) {
                        root.showHistory = false;
                        root._syncFileSearch();
                        event.accepted = true;
                        return;
                    }
                    if (root.filesOnly) {
                        root.filesOnly = false;
                        root.selectedIndex = 0;
                        root._syncFileSearch();
                        event.accepted = true;
                        return;
                    }
                    if (root.host) root.host.collapse();
                    event.accepted = true;
                }

                Text {
                    visible: searchInput.text.length === 0
                    text: root.showHistory
                          ? "Enter expression (sin(30°), 2^10, ln(e), 5!)..."
                          : (root.isFileMode
                             ? "Search files in ~ (Ctrl+Enter: open folder)..."
                             : "Search apps, files (/ or f ), or calculate...")
                    color: Theme.text3
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(12)
                }
            }

            Row {
                id: rightBarBtns
                anchors.right: parent.right
                anchors.rightMargin: Theme.px(4)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(4)

                // Clear input button
                Rectangle {
                    visible: searchInput.text.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(24); height: width
                    radius: Theme.px(7)
                    color: clearMa.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : "transparent"
                    Icon { anchors.centerIn: parent; name: "close"; size: Theme.px(15); color: Theme.text2 }
                    MouseArea {
                        id: clearMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: { searchInput.text = ""; searchInput.forceActiveFocus(); }
                    }
                }

                // Toggle files-only search mode
                Rectangle {
                    id: filesToggleBtn
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(26)
                    height: Theme.px(26)
                    radius: Theme.px(8)
                    color: root.isFileMode
                           ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.22)
                           : (filesBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(1, 1, 1, 0.05))
                    border.width: root.isFileMode ? 1 : 0
                    border.color: Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.5)

                    Icon {
                        anchors.centerIn: parent
                        name: "folder_open"
                        size: Theme.px(14)
                        color: root.isFileMode ? Theme.blue : Theme.text2
                    }

                    MouseArea {
                        id: filesBtnMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.filesOnly = !root.filesOnly;
                            root.showHistory = false;
                            root.selectedIndex = 0;
                            root._syncFileSearch();
                            searchInput.forceActiveFocus();
                        }
                    }
                }

                // Open calculator history button
                Rectangle {
                    id: histToggleBtn
                    anchors.verticalCenter: parent.verticalCenter
                    width: histRow.implicitWidth + Theme.px(12)
                    height: Theme.px(26)
                    radius: Theme.px(8)
                    color: root.showHistory
                           ? Qt.rgba(Theme.orange.r, Theme.orange.g, Theme.orange.b, 0.22)
                           : (histBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(1, 1, 1, 0.05))
                    border.width: root.showHistory ? 1 : 0
                    border.color: Qt.rgba(Theme.orange.r, Theme.orange.g, Theme.orange.b, 0.5)

                    Row {
                        id: histRow
                        anchors.centerIn: parent
                        spacing: Theme.px(4)
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "history"
                            size: Theme.px(14)
                            color: root.showHistory ? Theme.orange : Theme.text2
                        }
                        Text {
                            visible: Calculator.history.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: Calculator.history.length
                            color: root.showHistory ? Theme.orange : Theme.text3
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(10)
                            font.weight: Font.Bold
                            font.features: { "tnum": 1 }
                        }
                    }

                    MouseArea {
                        id: histBtnMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.showHistory = !root.showHistory;
                            if (root.showHistory) root.showHidden = false;
                            root.historyIndex = 0;
                            searchInput.forceActiveFocus();
                        }
                    }
                }

                // Open hidden apps view button
                Rectangle {
                    id: hiddenToggleBtn
                    visible: Apps.hiddenEntries.length > 0 || root.showHidden
                    anchors.verticalCenter: parent.verticalCenter
                    width: hiddenRow.implicitWidth + Theme.px(12)
                    height: Theme.px(26)
                    radius: Theme.px(8)
                    color: root.showHidden
                           ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.22)
                           : (hiddenBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(1, 1, 1, 0.05))
                    border.width: root.showHidden ? 1 : 0
                    border.color: Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.5)

                    Row {
                        id: hiddenRow
                        anchors.centerIn: parent
                        spacing: Theme.px(4)
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "visibility_off"
                            size: Theme.px(14)
                            color: root.showHidden ? Theme.blue : Theme.text2
                        }
                        Text {
                            visible: Apps.hiddenEntries.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: Apps.hiddenEntries.length
                            color: root.showHidden ? Theme.blue : Theme.text3
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(10)
                            font.weight: Font.Bold
                            font.features: { "tnum": 1 }
                        }
                    }

                    MouseArea {
                        id: hiddenBtnMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.showHidden = !root.showHidden;
                            if (root.showHidden) {
                                root.showHistory = false;
                                root.filesOnly = false;
                            }
                            searchInput.forceActiveFocus();
                        }
                    }
                }
            }
        }

        // Thin separator under search bar
        Rectangle {
            width: parent.width
            height: 1
            color: Qt.rgba(1, 1, 1, 0.08)
        }

        // ───────── AppImage / Launcher status banner ─────────
        Rectangle {
            id: statusBanner
            readonly property var st: Apps.launcherStatus
            readonly property bool isBusy: Apps.appImageBusy
            readonly property bool isErr: !isBusy && st !== null && !st.ok
            readonly property bool isAddedOrUpdated: !isBusy && st !== null && st.ok && (st.action === "added" || st.action === "updated")
            readonly property bool isHiddenAction: !isBusy && st !== null && st.ok && st.action === "hidden"
            visible: isBusy || st !== null
            width: parent.width
            height: Theme.px(38)
            radius: Theme.px(10)
            color: isErr ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.16)
                 : isAddedOrUpdated ? Qt.rgba(Theme.green.r, Theme.green.g, Theme.green.b, 0.14)
                 : isBusy ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.14)
                 : Qt.rgba(1, 1, 1, 0.07)
            border.width: 1
            border.color: isErr ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.45)
                        : isAddedOrUpdated ? Qt.rgba(Theme.green.r, Theme.green.g, Theme.green.b, 0.4)
                        : isBusy ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.4)
                        : Qt.rgba(1, 1, 1, 0.12)

            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.px(10)
                anchors.right: statusActions.left
                anchors.rightMargin: Theme.px(8)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(8)

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: statusBanner.isBusy ? "downloading"
                        : statusBanner.isErr ? "error_outline"
                        : statusBanner.isAddedOrUpdated ? "check_circle"
                        : statusBanner.isHiddenAction ? "visibility_off"
                        : "delete_outline"
                    size: Theme.px(16)
                    color: statusBanner.isErr ? Theme.red
                         : statusBanner.isAddedOrUpdated ? Theme.green
                         : statusBanner.isBusy ? Theme.blue
                         : Theme.text2
                }

                Text {
                    width: parent.width - Theme.px(24)
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    text: {
                        if (statusBanner.isBusy) return "Installing " + Apps.appImageBusyName + "...";
                        const st = statusBanner.st;
                        if (!st) return "";
                        if (!st.ok) return st.error || "Operation failed";
                        if (st.action === "added") return "Added " + (st.name || "AppImage");
                        if (st.action === "updated") return "Updated " + (st.name || "AppImage");
                        if (st.action === "hidden") return "Hidden " + (st.name || "app");
                        if (st.action === "removed") return "Removed " + (st.name || "app");
                        return "";
                    }
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(12)
                    font.weight: Font.Medium
                }
            }

            Row {
                id: statusActions
                anchors.right: parent.right
                anchors.rightMargin: Theme.px(8)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(4)

                Rectangle {
                    visible: statusBanner.isAddedOrUpdated || statusBanner.isHiddenAction
                    anchors.verticalCenter: parent.verticalCenter
                    width: statusActionTxt.implicitWidth + Theme.px(14)
                    height: Theme.px(24)
                    radius: Theme.px(7)
                    color: statusActionMa.containsMouse
                           ? Qt.rgba(1, 1, 1, 0.18)
                           : Qt.rgba(1, 1, 1, 0.1)

                    Text {
                        id: statusActionTxt
                        anchors.centerIn: parent
                        text: statusBanner.isAddedOrUpdated ? "Launch" : "Undo"
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(11)
                        font.weight: Font.DemiBold
                    }

                    MouseArea {
                        id: statusActionMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            const st = statusBanner.st;
                            if (!st) return;
                            if (statusBanner.isAddedOrUpdated) {
                                Apps.launchFromStatus(st);
                                Apps.dismissLauncherStatus();
                                if (root.host) root.host.collapse();
                            } else if (statusBanner.isHiddenAction) {
                                Apps.unhideApp(st.id);
                            }
                        }
                    }
                }

                Rectangle {
                    visible: !statusBanner.isBusy
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(22)
                    height: Theme.px(22)
                    radius: Theme.px(6)
                    color: statusCloseMa.containsMouse ? Qt.rgba(1, 1, 1, 0.14) : "transparent"

                    Icon {
                        anchors.centerIn: parent
                        name: "close"
                        size: Theme.px(13)
                        color: Theme.text2
                    }

                    MouseArea {
                        id: statusCloseMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: Apps.dismissLauncherStatus()
                    }
                }
            }
        }

        // ───────── Live calculator card ─────────
        Rectangle {
            id: calcCard
            visible: root.calcResult.valid
            width: parent.width
            height: Theme.px(74)
            radius: Theme.px(13)
            readonly property bool focusedCard: root.selectedIndex === -1
            readonly property bool justCopied: Calculator.lastCopied !== "" && Calculator.lastCopied === root.calcResult.formatted

            color: justCopied
                   ? Qt.rgba(Theme.ok.r, Theme.ok.g, Theme.ok.b, 0.22)
                   : (focusedCard
                      ? Qt.rgba(Theme.orange.r, Theme.orange.g, Theme.orange.b, 0.14)
                      : Qt.rgba(1, 1, 1, 0.06))
            border.width: 1
            border.color: justCopied
                          ? Qt.rgba(Theme.ok.r, Theme.ok.g, Theme.ok.b, 0.65)
                          : (focusedCard
                             ? Qt.rgba(Theme.orange.r, Theme.orange.g, Theme.orange.b, 0.45)
                             : Qt.rgba(1, 1, 1, 0.1))
            Behavior on color { ColorAnimation { duration: 160 } }
            Behavior on border.color { ColorAnimation { duration: 160 } }

            // Left accent capsule
            Rectangle {
                anchors.left: parent.left
                anchors.leftMargin: Theme.px(5)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.px(3)
                height: calcCard.focusedCard ? Theme.px(34) : Theme.px(16)
                radius: width / 2
                color: calcCard.justCopied ? Theme.ok : Theme.orange
                Behavior on height { Spring { epsilon: 0.5 } }
                Behavior on color { ColorAnimation { duration: 140 } }
            }

            // Left side: expression and large answer
            Column {
                anchors.left: parent.left
                anchors.leftMargin: Theme.px(16)
                anchors.right: calcActions.left
                anchors.rightMargin: Theme.px(10)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(2)

                Row {
                    width: parent.width
                    spacing: Theme.px(8)

                    Text {
                        text: root.calcResult.expr + " ="
                        color: Theme.text2
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(11)
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }

                    Text {
                        visible: root.calcResult.extra !== ""
                        text: root.calcResult.extra
                        color: Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(10)
                        font.features: { "tnum": 1 }
                    }
                }

                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: root.calcResult.formatted
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(22)
                    font.weight: Font.Bold
                    font.features: { "tnum": 1 }
                }
            }

            // Buttons on the right: Copy result and History
            Row {
                id: calcActions
                anchors.right: parent.right
                anchors.rightMargin: Theme.px(12)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(6)

                // Copy button (and save to history)
                Rectangle {
                    width: copyRow.implicitWidth + Theme.px(16)
                    height: Theme.px(32)
                    radius: Theme.px(9)
                    color: calcCard.justCopied
                           ? Qt.rgba(Theme.green.r, Theme.green.g, Theme.green.b, 0.22)
                           : (copyBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(1, 1, 1, 0.09))

                    Row {
                        id: copyRow
                        anchors.centerIn: parent
                        spacing: Theme.px(5)

                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: calcCard.justCopied ? "check" : "content_copy"
                            size: Theme.px(14)
                            color: calcCard.justCopied ? Theme.green : Theme.text
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: calcCard.justCopied ? "Copied" : "Copy"
                            color: calcCard.justCopied ? Theme.green : Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(11)
                            font.weight: Font.DemiBold
                        }
                    }

                    MouseArea {
                        id: copyBtnMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Calculator.recordAndCopy(root.calcResult.expr, root.calcResult.formatted);
                            searchInput.forceActiveFocus();
                        }
                    }
                }

                // Toggle history button from calculator card
                Rectangle {
                    width: Theme.px(32)
                    height: Theme.px(32)
                    radius: Theme.px(9)
                    color: root.showHistory
                           ? Qt.rgba(Theme.orange.r, Theme.orange.g, Theme.orange.b, 0.24)
                           : (cardHistMa.containsMouse ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(1, 1, 1, 0.08))

                    Icon {
                        anchors.centerIn: parent
                        name: "history"
                        size: Theme.px(16)
                        color: root.showHistory ? Theme.orange : Theme.text2
                    }

                    MouseArea {
                        id: cardHistMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.showHistory = !root.showHistory;
                            searchInput.forceActiveFocus();
                        }
                    }
                }
            }

            // Clicking the card itself also copies the result and saves to history
            MouseArea {
                anchors.left: parent.left
                anchors.right: calcActions.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    root.selectedIndex = -1;
                    Calculator.recordAndCopy(root.calcResult.expr, root.calcResult.formatted);
                    searchInput.forceActiveFocus();
                }
            }
        }

        // ───────── Calculation history section ─────────
        Column {
            id: historySection
            visible: root.showHistory
            width: parent.width
            spacing: Theme.px(6)

            // History header + quick function examples + clear
            Item {
                width: parent.width
                height: Theme.px(24)

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.px(6)
                    anchors.verticalCenter: parent.verticalCenter
                    text: "CALCULATION HISTORY"
                    color: Theme.text2
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(10)
                    font.weight: Font.Bold
                    font.letterSpacing: Theme.px(0.8)
                }

                Rectangle {
                    visible: Calculator.history.length > 0
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.px(4)
                    anchors.verticalCenter: parent.verticalCenter
                    width: clearHistTxt.implicitWidth + Theme.px(12)
                    height: Theme.px(20)
                    radius: Theme.px(6)
                    color: clearHistMa.containsMouse ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.18) : "transparent"

                    Text {
                        id: clearHistTxt
                        anchors.centerIn: parent
                        text: "Clear"
                        color: clearHistMa.containsMouse ? Theme.red : Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(10)
                        font.weight: Font.DemiBold
                    }

                    MouseArea {
                        id: clearHistMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Calculator.clearHistory();
                            searchInput.forceActiveFocus();
                        }
                    }
                }
            }

            // Empty history state with clickable function examples
            Rectangle {
                visible: Calculator.history.length === 0
                width: parent.width
                height: Theme.px(88)
                radius: Theme.px(11)
                color: Qt.rgba(1, 1, 1, 0.04)

                Column {
                    anchors.centerIn: parent
                    spacing: Theme.px(6)

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: "History is empty · Press Enter on a calculation to save and copy"
                        color: Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(11)
                    }

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: Theme.px(6)

                        Repeater {
                            model: ["sin(30°)", "2^10", "log2(1024)", "sqrt(144)", "5!", "ln(e^3)"]
                            Rectangle {
                                required property string modelData
                                width: sampleTxt.implicitWidth + Theme.px(14)
                                height: Theme.px(22)
                                radius: Theme.px(7)
                                color: sampleMa.containsMouse ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.06)

                                Text {
                                    id: sampleTxt
                                    anchors.centerIn: parent
                                    text: modelData
                                    color: Theme.text2
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.px(11)
                                }

                                MouseArea {
                                    id: sampleMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        searchInput.text = modelData;
                                        searchInput.forceActiveFocus();
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Saved calculations list
            ListView {
                id: historyList
                visible: Calculator.history.length > 0
                width: parent.width
                height: Math.min(Calculator.history.length * Theme.px(44), Theme.px(176))
                spacing: Theme.px(3)
                clip: true
                model: Calculator.history

                delegate: Rectangle {
                    id: histItem
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: Theme.px(42)
                    radius: Theme.px(10)

                    readonly property bool isSel: !root.calcResult.valid && index === root.historyIndex
                    readonly property bool itemCopied: Calculator.lastCopied !== "" && Calculator.lastCopied === modelData.result

                    color: isSel ? Qt.rgba(1, 1, 1, 0.11)
                         : histRowMa.containsMouse ? Qt.rgba(1, 1, 1, 0.06)
                         : Qt.rgba(1, 1, 1, 0.03)

                    // Expression on the left
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.px(12)
                        anchors.right: histRightRow.left
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        elide: Text.ElideRight
                        text: histItem.modelData.expr
                        color: Theme.text2
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(12)
                    }

                    // Result + actions on the right
                    Row {
                        id: histRightRow
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(6)

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "= " + histItem.modelData.result
                            color: histItem.itemCopied ? Theme.green : Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(13)
                            font.weight: Font.Bold
                            font.features: { "tnum": 1 }
                        }

                        // Button "Copy result"
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(26); height: width
                            radius: Theme.px(7)
                            color: copyHistMa.containsMouse ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)

                            Icon {
                                anchors.centerIn: parent
                                name: histItem.itemCopied ? "check" : "content_copy"
                                size: Theme.px(13)
                                color: histItem.itemCopied ? Theme.green : Theme.text2
                            }
                            MouseArea {
                                id: copyHistMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Calculator.copyText(histItem.modelData.result);
                                    searchInput.forceActiveFocus();
                                }
                            }
                        }

                        // Button "Insert expression into input"
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(26); height: width
                            radius: Theme.px(7)
                            color: insertHistMa.containsMouse ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)

                            Icon {
                                anchors.centerIn: parent
                                name: "north_west"
                                size: Theme.px(13)
                                color: Theme.text2
                            }
                            MouseArea {
                                id: insertHistMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    searchInput.text = histItem.modelData.expr;
                                    searchInput.forceActiveFocus();
                                }
                            }
                        }

                        // Delete entry button
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(24); height: width
                            radius: Theme.px(7)
                            color: delHistMa.containsMouse ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.2) : "transparent"

                            Icon {
                                anchors.centerIn: parent
                                name: "close"
                                size: Theme.px(13)
                                color: delHistMa.containsMouse ? Theme.red : Theme.text3
                            }
                            MouseArea {
                                id: delHistMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Calculator.removeHistoryAt(histItem.index);
                                    searchInput.forceActiveFocus();
                                }
                            }
                        }
                    }

                    // Clicking a history row copies the result
                    MouseArea {
                        id: histRowMa
                        anchors.left: parent.left
                        anchors.right: histRightRow.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onEntered: root.historyIndex = histItem.index
                        onClicked: {
                            Calculator.copyText(histItem.modelData.result);
                            searchInput.forceActiveFocus();
                        }
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 1
                color: Qt.rgba(1, 1, 1, 0.07)
            }
        }

        // ───────── Hidden apps section ─────────
        Column {
            id: hiddenSection
            visible: root.showHidden
            width: parent.width
            spacing: Theme.px(6)

            Item {
                width: parent.width
                height: Theme.px(24)

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.px(6)
                    anchors.verticalCenter: parent.verticalCenter
                    text: "HIDDEN APPS"
                    color: Theme.text2
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(10)
                    font.weight: Font.Bold
                    font.letterSpacing: Theme.px(0.8)
                }

                Rectangle {
                    visible: Apps.hiddenEntries.length > 0
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.px(4)
                    anchors.verticalCenter: parent.verticalCenter
                    width: restoreAllTxt.implicitWidth + Theme.px(12)
                    height: Theme.px(20)
                    radius: Theme.px(6)
                    color: restoreAllMa.containsMouse ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.18) : "transparent"

                    Text {
                        id: restoreAllTxt
                        anchors.centerIn: parent
                        text: "Restore all"
                        color: restoreAllMa.containsMouse ? Theme.blue : Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(10)
                        font.weight: Font.DemiBold
                    }

                    MouseArea {
                        id: restoreAllMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Apps.unhideAll();
                            root.showHidden = false;
                            searchInput.forceActiveFocus();
                        }
                    }
                }
            }

            Rectangle {
                visible: Apps.hiddenEntries.length === 0
                width: parent.width
                height: Theme.px(72)
                radius: Theme.px(11)
                color: Qt.rgba(1, 1, 1, 0.04)

                Text {
                    anchors.centerIn: parent
                    text: "No hidden applications"
                    color: Theme.text3
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(12)
                }
            }

            ListView {
                id: hiddenList
                visible: Apps.hiddenEntries.length > 0
                width: parent.width
                height: Math.min(Apps.hiddenEntries.length * Theme.px(48), Theme.px(240))
                spacing: Theme.px(2)
                clip: true
                model: Apps.hiddenEntries

                delegate: Rectangle {
                    id: hidRow
                    required property var modelData
                    width: ListView.view.width
                    height: Theme.px(46)
                    radius: Theme.px(10)
                    color: hidRowMa.containsMouse ? Qt.rgba(1, 1, 1, 0.07) : Qt.rgba(1, 1, 1, 0.03)

                    MouseArea {
                        id: hidRowMa
                        anchors.fill: parent
                        hoverEnabled: true
                    }

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.px(12)
                        anchors.right: hidActions.left
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(10)

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(30)
                            height: width
                            radius: Theme.px(8)
                            color: Qt.rgba(1, 1, 1, 0.06)

                            IconImage {
                                anchors.centerIn: parent
                                implicitSize: Theme.px(20)
                                source: Quickshell.iconPath(hidRow.modelData.icon || "application-x-executable", "application-x-executable")
                            }
                        }

                        Text {
                            width: parent.width - Theme.px(40)
                            anchors.verticalCenter: parent.verticalCenter
                            elide: Text.ElideRight
                            text: hidRow.modelData.name || hidRow.modelData.id
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(12)
                            font.weight: Font.DemiBold
                        }
                    }

                    Row {
                        id: hidActions
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(10)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(4)

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: restoreBtnTxt.implicitWidth + Theme.px(14)
                            height: Theme.px(24)
                            radius: Theme.px(7)
                            color: restoreBtnMa.containsMouse ? Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.24) : Qt.rgba(1, 1, 1, 0.08)

                            Text {
                                id: restoreBtnTxt
                                anchors.centerIn: parent
                                text: "Restore"
                                color: restoreBtnMa.containsMouse ? Theme.blue : Theme.text2
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(11)
                                font.weight: Font.DemiBold
                            }

                            MouseArea {
                                id: restoreBtnMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Apps.unhideApp(hidRow.modelData.id);
                                    if (Apps.hiddenEntries.length === 0) root.showHidden = false;
                                }
                            }
                        }

                        Rectangle {
                            readonly property bool canDel: Apps.isUserDeletable(hidRow.modelData)
                            readonly property bool confirming: root.confirmDeleteId === Apps._normId(hidRow.modelData.id)
                            visible: canDel
                            anchors.verticalCenter: parent.verticalCenter
                            width: confirming ? hidDelConfirmTxt.implicitWidth + Theme.px(12) : Theme.px(24)
                            height: Theme.px(24)
                            radius: Theme.px(7)
                            color: confirming
                                   ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.26)
                                   : (hidDelMa.containsMouse ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.18) : "transparent")

                            Icon {
                                visible: !parent.confirming
                                anchors.centerIn: parent
                                name: "delete_outline"
                                size: Theme.px(14)
                                color: hidDelMa.containsMouse ? Theme.red : Theme.text3
                            }

                            Text {
                                id: hidDelConfirmTxt
                                visible: parent.confirming
                                anchors.centerIn: parent
                                text: "Delete?"
                                color: Theme.red
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(10)
                                font.weight: Font.Bold
                            }

                            MouseArea {
                                id: hidDelMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    const norm = Apps._normId(hidRow.modelData.id);
                                    if (root.confirmDeleteId === norm) {
                                        root.confirmDeleteId = "";
                                        confirmDeleteTimer.stop();
                                        Apps.removeApp(hidRow.modelData);
                                    } else {
                                        root.armConfirmDelete(norm);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ───────── Files-only empty / loading state ─────────
        Rectangle {
            visible: !root.showHidden && root.isFileMode && root.items.length === 0
            width: parent.width
            height: Theme.px(88)
            radius: Theme.px(11)
            color: Qt.rgba(1, 1, 1, 0.04)

            Text {
                anchors.centerIn: parent
                text: !root.fileSearchActive
                      ? "Type to search files in ~"
                      : (FileSearch.searching ? "Searching files..." : "No matching files found")
                color: Theme.text3
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(12)
            }
        }

        // ───────── Vertical application & file list ─────────
        ListView {
            id: list
            visible: !root.showHidden && root.items.length > 0
            width: parent.width
            height: {
                let maxH = Theme.px(312);
                if (statusBanner.visible) maxH -= Theme.px(46);
                if (root.calcResult.valid) maxH -= Theme.px(82);
                if (root.showHistory) maxH -= Theme.px(150);
                let totalH = 0;
                for (let i = 0; i < root.items.length; i++) {
                    totalH += root.items[i].kind === "header" ? Theme.px(24) : Theme.px(52);
                }
                return Math.max(Theme.px(52), Math.min(maxH, totalH));
            }
            spacing: Theme.px(2)
            clip: true
            model: root.items

            delegate: Item {
                id: rowWrap
                required property var modelData
                required property int index
                readonly property bool isHeader: modelData.kind === "header"
                readonly property bool isFile: modelData.kind === "file"
                readonly property bool selected: !isHeader && index === root.selectedIndex

                width: ListView.view.width
                height: isHeader ? Theme.px(22) : Theme.px(50)

                // Section header ("FILES")
                Item {
                    visible: rowWrap.isHeader
                    anchors.fill: parent

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        text: rowWrap.isHeader ? rowWrap.modelData.title : ""
                        color: Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(10)
                        font.weight: Font.Bold
                        font.letterSpacing: Theme.px(0.8)
                    }

                    Text {
                        visible: rowWrap.isHeader && rowWrap.modelData.loading
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Searching..."
                        color: Theme.text3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(10)
                    }
                }

                // Selectable app or file row
                Rectangle {
                    id: rowItem
                    visible: !rowWrap.isHeader
                    anchors.fill: parent
                    radius: Theme.px(11)

                    color: rowWrap.selected ? Qt.rgba(1, 1, 1, 0.11)
                         : rowMa.containsMouse ? Qt.rgba(1, 1, 1, 0.06)
                         : "transparent"
                    Behavior on color { ColorAnimation { duration: 120 } }

                    // Vertical indicator capsule on the left of selected item
                    Rectangle {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.px(4)
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.px(3)
                        height: rowWrap.selected ? Theme.px(22) : Theme.px(6)
                        radius: width / 2
                        color: rowWrap.isFile ? Theme.blue : Theme.text
                        opacity: rowWrap.selected ? 1 : 0
                        Behavior on height { Spring { epsilon: 0.5 } }
                        Behavior on opacity { NumberAnimation { duration: 130 } }
                    }

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.px(14)
                        anchors.rightMargin: Theme.px(12)
                        spacing: Theme.px(12)

                        // App or file icon backdrop
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(34)
                            height: width
                            radius: Theme.px(9)
                            color: rowWrap.isFile
                                   ? Qt.rgba(rowWrap.modelData.file.iconColor.r, rowWrap.modelData.file.iconColor.g, rowWrap.modelData.file.iconColor.b, 0.14)
                                   : Qt.rgba(1, 1, 1, 0.06)

                            IconImage {
                                visible: !rowWrap.isFile && !rowWrap.isHeader
                                anchors.centerIn: parent
                                implicitSize: Theme.px(22)
                                source: (!rowWrap.isFile && !rowWrap.isHeader)
                                        ? Quickshell.iconPath(rowWrap.modelData.entry.icon || "application-x-executable", "application-x-executable")
                                        : ""
                            }

                            Icon {
                                visible: rowWrap.isFile
                                anchors.centerIn: parent
                                name: rowWrap.isFile ? rowWrap.modelData.file.icon : "draft"
                                size: Theme.px(18)
                                color: rowWrap.isFile ? rowWrap.modelData.file.iconColor : Theme.text2
                            }
                        }

                        // Title and description / relative path
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - Theme.px(rowWrap.isFile ? 84 : 52)
                            spacing: Theme.px(1)

                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                text: rowWrap.isFile
                                      ? rowWrap.modelData.file.name
                                      : (!rowWrap.isHeader ? (rowWrap.modelData.entry.name || rowWrap.modelData.entry.id) : "")
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(13)
                                font.weight: Font.DemiBold
                            }

                            Text {
                                width: parent.width
                                elide: rowWrap.isFile ? Text.ElideMiddle : Text.ElideRight
                                text: rowWrap.isFile
                                      ? rowWrap.modelData.file.relDir
                                      : (!rowWrap.isHeader ? (rowWrap.modelData.entry.genericName || rowWrap.modelData.entry.comment || rowWrap.modelData.entry.id) : "")
                                color: Theme.text2
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(11)
                            }
                        }
                    }

                    MouseArea {
                        id: rowMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onEntered: if (!rowWrap.isHeader) root.selectedIndex = rowWrap.index
                        onClicked: mouse => {
                            if (rowWrap.isHeader) return;
                            if (rowWrap.isFile) {
                                if ((mouse.modifiers & Qt.ControlModifier) !== 0) {
                                    FileSearch.openFolder(rowWrap.modelData.file);
                                } else {
                                    FileSearch.open(rowWrap.modelData.file.path);
                                }
                                if (root.host) root.host.collapse();
                                return;
                            }
                            Apps.launch(rowWrap.modelData.entry);
                            if (root.host) root.host.collapse();
                        }
                    }

                    // Open parent folder button for file rows
                    Rectangle {
                        visible: rowWrap.isFile && (rowWrap.selected || rowMa.containsMouse || folderBtnMa.containsMouse)
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(10)
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.px(26)
                        height: Theme.px(26)
                        radius: Theme.px(7)
                        color: folderBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(1, 1, 1, 0.08)

                        Icon {
                            anchors.centerIn: parent
                            name: "folder_open"
                            size: Theme.px(14)
                            color: folderBtnMa.containsMouse ? Theme.blue : Theme.text2
                        }

                        MouseArea {
                            id: folderBtnMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                if (rowWrap.isFile) {
                                    FileSearch.openFolder(rowWrap.modelData.file);
                                    if (root.host) root.host.collapse();
                                }
                            }
                        }
                    }

                    // Hide & Delete buttons for app rows
                    Row {
                        id: appRowActions
                        readonly property var appEntry: (!rowWrap.isFile && !rowWrap.isHeader) ? rowWrap.modelData.entry : null
                        readonly property string normId: appEntry ? Apps._normId(appEntry.id) : ""
                        readonly property bool isRealApp: appEntry !== null && normId !== "" && normId !== "dynamic-notch-settings"
                        readonly property bool canDelete: isRealApp && Apps.isUserDeletable(appEntry)
                        readonly property bool confirmingDel: canDelete && root.confirmDeleteId === normId
                        visible: isRealApp && (rowWrap.selected || rowMa.containsMouse || hideBtnMa.containsMouse || delBtnMa.containsMouse || confirmingDel)
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(10)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(4)

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Theme.px(26)
                            height: Theme.px(26)
                            radius: Theme.px(7)
                            color: hideBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(1, 1, 1, 0.08)

                            Icon {
                                anchors.centerIn: parent
                                name: "visibility_off"
                                size: Theme.px(14)
                                color: hideBtnMa.containsMouse ? Theme.text : Theme.text2
                            }

                            MouseArea {
                                id: hideBtnMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (appRowActions.appEntry) {
                                        Apps.hideApp(appRowActions.appEntry);
                                        searchInput.forceActiveFocus();
                                    }
                                }
                            }
                        }

                        Rectangle {
                            visible: appRowActions.canDelete
                            anchors.verticalCenter: parent.verticalCenter
                            width: appRowActions.confirmingDel ? delConfirmTxt.implicitWidth + Theme.px(12) : Theme.px(26)
                            height: Theme.px(26)
                            radius: Theme.px(7)
                            color: appRowActions.confirmingDel
                                   ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.28)
                                   : (delBtnMa.containsMouse ? Qt.rgba(Theme.red.r, Theme.red.g, Theme.red.b, 0.18) : Qt.rgba(1, 1, 1, 0.08))

                            Icon {
                                visible: !appRowActions.confirmingDel
                                anchors.centerIn: parent
                                name: "delete_outline"
                                size: Theme.px(14)
                                color: delBtnMa.containsMouse ? Theme.red : Theme.text2
                            }

                            Text {
                                id: delConfirmTxt
                                visible: appRowActions.confirmingDel
                                anchors.centerIn: parent
                                text: "Delete?"
                                color: Theme.red
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(10)
                                font.weight: Font.Bold
                            }

                            MouseArea {
                                id: delBtnMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (!appRowActions.appEntry) return;
                                    if (appRowActions.confirmingDel) {
                                        root.confirmDeleteId = "";
                                        confirmDeleteTimer.stop();
                                        Apps.removeApp(appRowActions.appEntry);
                                    } else {
                                        root.armConfirmDelete(appRowActions.normId);
                                    }
                                    searchInput.forceActiveFocus();
                                }
                            }
                        }
                    }
                }
            }
        }

        // ───────── Persistent Drag & Drop hint ─────────
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Theme.px(5)
            opacity: 0.65

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "install_desktop"
                size: Theme.px(12)
                color: Theme.text3
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Drag & drop .AppImage or executable to install"
                color: Theme.text3
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(10)
            }
        }
    }

    // ───────── Full-panel AppImage Drag & Drop overlay ─────────
    DropArea {
        id: launcherDropArea
        anchors.fill: parent
        z: 50

        onEntered: drag => {
            const paths = Apps.extractAppImagePaths(drag.urls);
            if (paths.length === 0) {
                drag.accepted = false;
                return;
            }
            drag.accepted = true;
            root.dragCount = paths.length;
            root.dragHovering = true;
            if (root.host && typeof root.host.cancelDragExitTimer === "function") {
                root.host.cancelDragExitTimer();
            }
        }

        onExited: {
            root.dragHovering = false;
            root.dragCount = 0;
            if (root.host && typeof root.host.scheduleDragExit === "function") {
                root.host.scheduleDragExit();
            }
        }

        onDropped: drop => {
            const paths = Apps.extractAppImagePaths(drop.urls);
            root.dragHovering = false;
            root.dragCount = 0;
            if (paths.length > 0) {
                drop.accepted = true;
                Apps.installAppImages(paths);
                if (root.host && typeof root.host.endDragSession === "function") {
                    root.host.endDragSession(true);
                }
            } else {
                drop.accepted = false;
                if (root.host && typeof root.host.endDragSession === "function") {
                    root.host.endDragSession(false);
                }
            }
        }
    }

    Rectangle {
        visible: root.dragHovering
        anchors.fill: parent
        z: 51
        radius: Theme.px(14)
        color: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.9)
        border.width: 2
        border.color: Theme.blue

        Column {
            anchors.centerIn: parent
            spacing: Theme.px(8)

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Theme.px(44)
                height: Theme.px(44)
                radius: Theme.px(12)
                color: Qt.rgba(Theme.blue.r, Theme.blue.g, Theme.blue.b, 0.18)

                Icon {
                    anchors.centerIn: parent
                    name: "install_desktop"
                    size: Theme.px(24)
                    color: Theme.blue
                }
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: root.dragCount > 1
                      ? ("Drop " + root.dragCount + " apps to add")
                      : "Drop AppImage or executable to add"
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(14)
                font.weight: Font.Bold
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Copies to ~/.local/share & creates launcher entry"
                color: Theme.text2
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(11)
            }
        }
    }
}
