import QtQuick
import Quickshell
import Quickshell.Io
import qs.services
import qs.components

// Quick notes panel (saved under $XDG_STATE_HOME/dynamic-notch/notes/).
Item {
    id: root
    property var host: null
    property bool wantsKeyboard: true
    property bool wantsTextInput: true
    property var notes: []              // [{ name: "note.md", title: "note", path: "..." }]
    property string currentTitle: "Note"
    property string currentPath: ""
    property bool _loadingContent: false
    // Path the debounced text belongs to, and the note currently being read back.
    // Both guard against async races when the user switches notes quickly.
    property string _pendingSavePath: ""
    property string _readTarget: ""

    implicitWidth: Theme.px(560)
    implicitHeight: row.implicitHeight

    function focusInput() {
        editor.forceActiveFocus();
    }

    readonly property string stateDir: (Quickshell.env("XDG_STATE_HOME")
                                       || (Quickshell.env("HOME") + "/.local/state")) + "/dynamic-notch"
    readonly property string notesDir: stateDir + "/notes"
    readonly property string legacyNotesDir: Quickshell.env("HOME") + "/.local/state/dynamic-notch/notes"

    function refreshList() {
        listProc.running = false;
        listProc.running = true;
    }

    // Flush a pending debounced edit before the target path changes, so the text is
    // always written to the note it was typed into (not to the newly selected one).
    function flushPendingSave() {
        if (!saveDebounce.running) return;
        saveDebounce.stop();
        saveCurrent();
    }

    function openNote(n) {
        if (!n) return;
        flushPendingSave();
        currentTitle = n.title;
        currentPath = n.path;
        _readTarget = n.path;
        readProc.running = false;
        readProc.command = ["cat", "--", n.path];
        readProc.running = true;
    }

    function _ensureNotePath() {
        if (currentPath) return;
        const name = "Note_" + Qt.formatDateTime(new Date(), "hhmmss_zzz");
        currentTitle = name;
        currentPath = notesDir + "/" + name + ".md";
    }

    function createNote() {
        flushPendingSave();
        const name = "Note_" + Qt.formatDateTime(new Date(), "hhmmss_zzz");
        const path = notesDir + "/" + name + ".md";
        currentTitle = name;
        currentPath = path;
        _loadingContent = true;
        editor.text = "";
        _loadingContent = false;
        saveProc.command = [
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$3.tmp.$$\" && printf '%s' \"$2\" > \"$tmp\" && mv -f \"$tmp\" \"$3\"",
            "_", notesDir, "", path
        ];
        saveProc.running = false;
        saveProc.running = true;
        editor.forceActiveFocus();
    }

    function deleteCurrent() {
        if (!currentPath) return;
        saveDebounce.stop();
        _pendingSavePath = "";
        _readTarget = "";
        Quickshell.execDetached(["rm", "-f", "--", currentPath]);
        currentPath = "";
        currentTitle = "";
        _loadingContent = true;
        editor.text = "";
        _loadingContent = false;
        refreshList();
    }

    function saveCurrent() {
        // Write to the path captured when the edit was scheduled, not to whatever
        // `currentPath` happens to be when the timer fires.
        const target = _pendingSavePath !== "" ? _pendingSavePath : currentPath;
        _pendingSavePath = "";
        if (!target) return;
        // Write to a temp file first so a crash or a closed panel never truncates an existing note.
        Quickshell.execDetached([
            "sh", "-c",
            "mkdir -p \"$1\" && tmp=\"$3.tmp.$$\" && printf '%s' \"$2\" > \"$tmp\" && mv -f \"$tmp\" \"$3\"",
            "_", notesDir, editor.text, target
        ]);
    }

    Component.onDestruction: {
        flushPendingSave();
    }

    Process {
        id: saveProc
        onExited: root.refreshList()
    }

    Timer {
        id: saveDebounce
        interval: 250
        onTriggered: root.saveCurrent()
    }

    Process {
        id: listProc
        running: true
        command: [
            "sh", "-c",
            "N=\"$1\"; L=\"$2\"; mkdir -p \"$N\"; " +
            "if [ \"$N\" != \"$L\" ] && [ -d \"$L\" ] && [ ! -e \"$N/.migrated\" ]; then " +
            "  cp -n \"$L\"/*.md \"$N\"/ 2>/dev/null; : > \"$N/.migrated\"; " +
            "fi; " +
            "ls -1t \"$N\"/*.md 2>/dev/null",
            "_", notesDir, legacyNotesDir
        ]
        stdout: StdioCollector {
            onStreamFinished: {
                const lines = text.trim().split("\n").filter(s => s.length > 0);
                const arr = [];
                for (const p of lines) {
                    const base = p.split("/").pop();
                    const title = base.replace(/\.md$/, "");
                    arr.push({ name: base, title: title, path: p });
                }
                root.notes = arr;
                if (!root.currentPath && arr.length > 0)
                    root.openNote(arr[0]);
            }
        }
    }

    Process {
        id: readProc
        stdout: StdioCollector {
            onStreamFinished: {
                // Drop stale reads: if another note was selected while `cat` was running,
                // inserting this text would overwrite the new note on the next save.
                if (root._readTarget !== root.currentPath) return;
                root._loadingContent = true;
                editor.text = text;
                root._loadingContent = false;
            }
        }
    }

    Row {
        id: row
        width: parent.width
        spacing: Theme.px(10)

        // Left column — notes list
        Rectangle {
            width: Theme.px(210)
            height: Theme.px(240)
            radius: Theme.px(18)
            color: Theme.card

            Column {
                anchors.fill: parent
                anchors.margins: Theme.px(10)
                spacing: Theme.px(8)

                // "+ New Note" button
                Rectangle {
                    width: parent.width
                    height: Theme.px(34)
                    radius: Theme.px(10)
                    color: newMa.containsMouse ? Theme.blue : Qt.rgba(1, 1, 1, 0.1)

                    Row {
                        anchors.centerIn: parent
                        spacing: Theme.px(6)
                        Icon { name: "add"; size: Theme.px(17); anchors.verticalCenter: parent.verticalCenter }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "New Note"
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(12)
                            font.weight: Font.DemiBold
                        }
                    }
                    MouseArea {
                        id: newMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.createNote()
                    }
                }

                ListView {
                    width: parent.width
                    height: parent.height - Theme.px(42)
                    spacing: Theme.px(4)
                    clip: true
                    model: root.notes

                    delegate: Rectangle {
                        id: nItem
                        required property var modelData
                        width: ListView.view.width
                        height: Theme.px(32)
                        radius: Theme.px(9)
                        readonly property bool active: root.currentPath === modelData.path
                        color: active ? Theme.cardHover : "transparent"

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.px(10)
                            anchors.rightMargin: Theme.px(8)
                            spacing: Theme.px(6)
                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: "description"
                                size: Theme.px(15)
                                color: nItem.active ? Theme.orange : Theme.text2
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - Theme.px(24)
                                elide: Text.ElideRight
                                text: nItem.modelData.title
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(12)
                                font.weight: nItem.active ? Font.DemiBold : Font.Normal
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.openNote(nItem.modelData)
                        }
                    }
                }
            }
        }

        // Right pane — note editor
        Rectangle {
            width: parent.width - Theme.px(220)
            height: Theme.px(240)
            radius: Theme.px(18)
            color: Theme.card

            Column {
                anchors.fill: parent
                anchors.margins: Theme.px(14)
                spacing: Theme.px(8)

                Item {
                    width: parent.width
                    height: Theme.px(24)

                    Text {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.currentTitle || "Note"
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.px(14)
                        font.weight: Font.Bold
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(10)

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Autosaved"
                            color: Theme.text3
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(10)
                        }

                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "delete"
                            size: Theme.px(17)
                            color: Theme.red
                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -Theme.px(4)
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.deleteCurrent()
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: Theme.divider }

                Flickable {
                    id: flick
                    width: parent.width
                    height: parent.height - Theme.px(38)
                    contentWidth: width
                    contentHeight: Math.max(height, editor.paintedHeight + Theme.px(20))
                    clip: true

                    TextEdit {
                        id: editor
                        width: flick.width
                        height: Math.max(flick.height, paintedHeight + Theme.px(20))
                        color: Theme.text
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.px(13)
                        selectionColor: Theme.blue
                        cursorDelegate: Caret {}
                        wrapMode: TextEdit.Wrap
                        onTextChanged: {
                            if (!root._loadingContent) {
                                if (!root.currentPath && editor.text.length > 0)
                                    root._ensureNotePath();
                                if (root.currentPath) {
                                    root._pendingSavePath = root.currentPath;
                                    saveDebounce.restart();
                                }
                            }
                        }

                        Text {
                            visible: editor.text.length === 0
                            text: "Start typing a note..."
                            color: Theme.text3
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(13)
                        }
                    }
                }
            }
        }
    }
}
