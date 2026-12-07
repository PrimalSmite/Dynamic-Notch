import QtQuick
import QtQuick.Effects
import Quickshell
import Quickshell.Widgets
import qs.services
import qs.components

// macOS-inspired Liquid Glass session lock surface:
// - Compact mode: gently blurred desktop wallpaper, large top clock, compact frosted media card, bottom avatar & password pill
// - Expanded mode (click album cover): heavily blurred album art backdrop, shrunk clock, large centered cover art (+ optional lyrics)
// - Live frosted notification stack in top-right corner
Item {
    id: root
    property var screen: null

    readonly property bool hasMedia: Media.player !== null && Media.trackTitle !== ""
    readonly property string artUrl: Media.trackArtUrl !== ""
        ? Media.trackArtUrl
        : ((Media.player && Media.player.trackArtUrl) ? Media.player.trackArtUrl : "")
    readonly property bool showExpandedArt: hasMedia && Lock.mediaExpanded && (artUrl !== "" || Lock.lyricsOpen)

    readonly property real mediaCardW: Math.min(344, Math.max(300, Math.round(root.width * 0.18)))
    readonly property real artSize: Math.min(344, Math.max(210, Math.round(root.height * 0.315)))

    // Incremented during layout transitions so GlassSurface cards stay aligned with the blurred backdrop
    property real _layoutTick: 0
    property int _timeTick: 0

    property bool entered: false
    readonly property bool exiting: Lock.unlocking
    readonly property bool uiVisible: entered && !exiting
    property bool backdropLive: true
    property bool clearingNotifs: false
    property bool capsOffToast: false
    property bool _prevCapsLock: Keyboard.capsLock

    Timer {
        id: capsPollTimer
        interval: 180
        running: Lock.locked && !Lock.unlocking
        repeat: true
        onTriggered: Keyboard.pollCaps()
    }

    Timer {
        id: capsOffTimer
        interval: 1200
        repeat: false
        onTriggered: root.capsOffToast = false
    }

    Connections {
        target: Keyboard
        function onCapsLockChanged() {
            if (Keyboard.capsLock) {
                capsOffTimer.stop();
                root.capsOffToast = false;
            } else if (root._prevCapsLock && Lock.locked && !Lock.unlocking) {
                root.capsOffToast = true;
                capsOffTimer.restart();
            }
            root._prevCapsLock = Keyboard.capsLock;
        }
    }

    opacity: 1.0
    Component.onCompleted: {
        Qt.callLater(() => {
            root.entered = true;
            root.kickBackdropLive();
            root.focusPassword();
        });
        initSyncTimer.start();
    }

    onExitingChanged: {
        if (exiting) {
            backdropLive = false;
            exitFadeAnim.restart();
        }
    }

    function kickBackdropLive() {
        backdropLive = true;
        backdropFreezeTimer.restart();
    }

    Timer {
        id: backdropFreezeTimer
        interval: 560
        repeat: false
        onTriggered: {
            root.backdropLive = false;
            root._layoutTick++;
        }
    }

    Timer {
        id: clearNotifsTimer
        interval: 260
        repeat: false
        onTriggered: {
            Notifs.clear();
            root.clearingNotifs = false;
        }
    }

    function clearAllNotifications() {
        if (clearingNotifs || Notifs.list.length === 0) return;
        const count = Math.min(5, Notifs.list.length);
        clearNotifsTimer.interval = count * 35 + 220;
        clearingNotifs = true;
        clearNotifsTimer.restart();
    }

    Timer {
        id: initSyncTimer
        interval: 80
        repeat: false
        onTriggered: root._layoutTick++
    }

    SequentialAnimation {
        id: exitFadeAnim
        PauseAnimation { duration: 160 }
        NumberAnimation {
            target: root
            property: "opacity"
            to: 0.0
            duration: 180
            easing.type: Easing.OutCubic
        }
    }

    // Refresh notification relative timestamps ("7m ago") while locked
    Timer {
        interval: 30000
        running: Lock.locked
        repeat: true
        onTriggered: root._timeTick++
    }

    // Sync glass backdrop rects smoothly while expand/collapse animates
    Timer {
        id: layoutSyncTimer
        interval: 16
        repeat: true
        running: false
        onTriggered: root._layoutTick++
    }
    Timer {
        id: layoutSyncStopTimer
        interval: 520
        repeat: false
        onTriggered: {
            layoutSyncTimer.stop();
            root._layoutTick++;
        }
    }

    function scheduleGlassSync() {
        layoutSyncTimer.start();
        layoutSyncStopTimer.restart();
    }

    onShowExpandedArtChanged: {
        kickBackdropLive();
        scheduleGlassSync();
    }
    onHasMediaChanged: scheduleGlassSync()
    onWidthChanged: {
        kickBackdropLive();
        root._layoutTick++;
    }
    onHeightChanged: {
        kickBackdropLive();
        root._layoutTick++;
    }

    function focusPassword() {
        if (pwInput && pwInput.visible) {
            pwInput.forceActiveFocus();
        }
    }

    Connections {
        target: Notifs
        function onListChanged() {
            if (Lock.locked) root.scheduleGlassSync();
        }
    }

    Connections {
        target: Lock
        function onFocusRequested() { root.focusPassword(); }
        function onAuthFailed() {
            shakeAnim.restart();
            Qt.callLater(root.focusPassword);
        }
        function onPasswordChanged() {
            if (pwInput.text !== Lock.password) {
                pwInput.text = Lock.password;
                pwInput.cursorPosition = pwInput.text.length;
            }
        }
    }

    // ── 1. Base Background Sources (Capped to screen size) ──
    Item {
        id: bgLayer
        anchors.fill: parent
        layer.enabled: true
        layer.smooth: true
        layer.textureSize: Qt.size(Math.max(1, Math.round(width / 2)), Math.max(1, Math.round(height / 2)))

        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#1A2233" }
                GradientStop { position: 0.5; color: "#121722" }
                GradientStop { position: 1.0; color: "#0B0E14" }
            }
        }

        Image {
            id: wallImg
            anchors.fill: parent
            source: Lock.wallpaperUrl
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            smooth: true
            cache: true
            sourceSize: Qt.size(Math.max(1, root.width), Math.max(1, root.height))
            onStatusChanged: if (status === Image.Ready) root.kickBackdropLive()
        }

        Image {
            id: artBgImg
            anchors.fill: parent
            source: root.artUrl
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            smooth: true
            cache: true
            sourceSize: Qt.size(Math.max(1, root.width), Math.max(1, root.height))
            opacity: (root.showExpandedArt && status === Image.Ready) ? 1.0 : 0.0
            Behavior on opacity { NumberAnimation { duration: 420; easing.type: Easing.InOutCubic } }
            onStatusChanged: if (status === Image.Ready) root.kickBackdropLive()
        }
    }

    // Shared half-res heavily-blurred backdrop sampled by GlassSurface cards
    Item {
        id: frostedBackdrop
        anchors.fill: parent
        layer.enabled: true
        layer.smooth: true
        layer.textureSize: Qt.size(Math.max(1, Math.round(width / 2)), Math.max(1, Math.round(height / 2)))

        MultiEffect {
            anchors.fill: parent
            source: bgLayer
            blurEnabled: true
            blurMax: 48
            blur: 1.0
            brightness: 0.04
            saturation: 0.24
        }
    }

    // Visible screen background: pre-baked static blur layers crossfaded via GPU opacity + scale (0 blur passes per frame)
    Item {
        id: bgContainer
        anchors.fill: parent
        opacity: (root.entered || Lock.startupLock) ? 1.0 : 0.0
        scale: root.exiting ? 1.05 : ((root.entered || Lock.startupLock) ? 1.0 : 1.06)

        Behavior on opacity {
            enabled: !Lock.startupLock && !root.exiting
            NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
        }
        Behavior on scale {
            enabled: root.exiting || !Lock.startupLock
            NumberAnimation {
                duration: root.exiting ? 340 : 460
                easing.type: root.exiting ? Easing.InOutCubic : Easing.OutCubic
            }
        }

        // Sharp wallpaper base (revealed during unlock unblur)
        Image {
            anchors.fill: parent
            source: Lock.wallpaperUrl
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            smooth: true
            cache: true
            sourceSize: Qt.size(Math.max(1, root.width), Math.max(1, root.height))
        }

        // Pre-baked gentle wallpaper blur
        Item {
            anchors.fill: parent
            opacity: root.exiting ? 0.0 : ((root.entered || Lock.startupLock) ? 1.0 : 0.0)
            Behavior on opacity {
                enabled: root.exiting || !Lock.startupLock
                NumberAnimation {
                    duration: root.exiting ? 300 : 420
                    easing.type: root.exiting ? Easing.InOutCubic : Easing.OutCubic
                }
            }
            layer.enabled: true
            layer.smooth: true
            layer.textureSize: Qt.size(Math.max(1, Math.round(width / 2)), Math.max(1, Math.round(height / 2)))

            MultiEffect {
                anchors.fill: parent
                source: wallImg
                blurEnabled: true
                blurMax: 48
                blur: 0.36
                saturation: 0.05
            }
        }

        // Pre-baked heavy album art bokeh blur
        Item {
            anchors.fill: parent
            opacity: (!root.exiting && root.showExpandedArt && artBgImg.status === Image.Ready) ? 1.0 : 0.0
            Behavior on opacity { NumberAnimation { duration: 420; easing.type: Easing.InOutCubic } }
            layer.enabled: true
            layer.smooth: true
            layer.textureSize: Qt.size(Math.max(1, Math.round(width / 2)), Math.max(1, Math.round(height / 2)))

            MultiEffect {
                anchors.fill: parent
                source: artBgImg
                blurEnabled: true
                blurMax: 64
                blur: 1.0
                saturation: 0.16
            }
        }

        // Ambient contrast scrim + gentle bottom vignette
        Rectangle {
            anchors.fill: parent
            opacity: root.exiting ? 0.0 : 1.0
            color: root.showExpandedArt ? Qt.rgba(0, 0, 0, 0.22) : Qt.rgba(0, 0, 0, 0.14)
            Behavior on color { ColorAnimation { duration: 420 } }
            Behavior on opacity { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
        }
        Rectangle {
            anchors.fill: parent
            opacity: root.exiting ? 0.0 : 1.0
            Behavior on opacity { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
            gradient: Gradient {
                GradientStop { position: 0.0; color: Qt.rgba(0, 0, 0, 0.12) }
                GradientStop { position: 0.45; color: "transparent" }
                GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 0.26) }
            }
        }
    }

    // Clicking empty background keeps keyboard focus on the password pill
    MouseArea {
        anchors.fill: parent
        onClicked: root.focusPassword()
    }

    // ── 2. Top-Right Status Icons (Keyboard Layout + Network) ──
    Row {
        id: topStatusRow
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: 14
        anchors.rightMargin: 18
        spacing: 12
        opacity: 0

        transform: Translate {
            id: statusTx
            x: 28
        }

        Connections {
            target: root
            function onEnteredChanged() {
                if (root.entered && !root.exiting) statusEnterAnim.restart();
            }
            function onExitingChanged() {
                if (root.exiting) {
                    statusEnterAnim.stop();
                    statusExitAnim.restart();
                }
            }
        }

        SequentialAnimation {
            id: statusEnterAnim
            PauseAnimation { duration: 70 }
            ParallelAnimation {
                NumberAnimation { target: statusTx; property: "x"; to: 0; duration: 380; easing.type: Easing.OutCubic }
                NumberAnimation { target: topStatusRow; property: "opacity"; to: 1.0; duration: 320; easing.type: Easing.OutCubic }
            }
        }
        ParallelAnimation {
            id: statusExitAnim
            NumberAnimation { target: statusTx; property: "x"; to: 34; duration: 220; easing.type: Easing.InCubic }
            NumberAnimation { target: topStatusRow; property: "opacity"; to: 0.0; duration: 190; easing.type: Easing.InCubic }
        }

        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: Lock.networkIcon
            size: 18
            color: Qt.rgba(1, 1, 1, 0.88)
        }
    }

    // ── 3. Top-Right Notification Stack (Liquid Glass Cards + Clear All) ──
    Column {
        id: notifStack
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: 40
        anchors.rightMargin: 16
        width: 312
        spacing: 8
        visible: Notifs.list.length > 0

        // "Clear all" frosted pill header
        Item {
            width: parent.width
            height: 28
            opacity: (root.entered && !root.exiting && !root.clearingNotifs) ? 1.0 : 0.0
            Behavior on opacity { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }

            GlassSurface {
                id: clearAllBtn
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: clearAllRow.implicitWidth + 20
                height: 28
                radius: 14
                backdrop: frostedBackdrop
                rootSurface: root
                liveBackdrop: root.backdropLive
                tintColor: clearAllMa.containsMouse ? Qt.rgba(0.16, 0.16, 0.18, 0.40) : Qt.rgba(0.10, 0.10, 0.12, 0.28)
                borderColor: Qt.rgba(1, 1, 1, clearAllMa.containsMouse ? 0.36 : 0.24)
                syncTick: root._layoutTick
                scale: clearAllMa.pressed ? 0.94 : 1.0
                Behavior on scale { Spring { epsilon: 0.01 } }

                Row {
                    id: clearAllRow
                    anchors.centerIn: parent
                    spacing: 5

                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "clear_all"
                        size: 14
                        color: Qt.rgba(1, 1, 1, 0.88)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Clear all"
                        color: Qt.rgba(1, 1, 1, 0.92)
                        font.family: "SF Pro Display"
                        font.pixelSize: 11
                        font.weight: Font.Medium
                    }
                }

                MouseArea {
                    id: clearAllMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        root.clearAllNotifications();
                        root.focusPassword();
                    }
                }
            }
        }

        Repeater {
            model: Notifs.list.slice(0, 5)

            Item {
                id: nSlot
                required property var modelData
                required property int index
                property bool dismissing: false
                property real targetH: nCard.revealed ? Math.max(60, nTextCol.implicitHeight + 24) : 60

                width: notifStack.width
                height: dismissing ? 0 : targetH
                clip: dismissing

                Behavior on height {
                    enabled: nSlot.dismissing
                    NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
                }

                function dismissSingle() {
                    if (dismissing || root.clearingNotifs) return;
                    dismissing = true;
                    singleDismissAnim.restart();
                }

                SequentialAnimation {
                    id: singleDismissAnim
                    ParallelAnimation {
                        NumberAnimation { target: nCardTx; property: "x"; to: 64; duration: 190; easing.type: Easing.InCubic }
                        NumberAnimation { target: nCard; property: "opacity"; to: 0.0; duration: 170; easing.type: Easing.InCubic }
                    }
                    PauseAnimation { duration: 40 }
                    ScriptAction { script: Notifs.dismiss(nSlot.modelData) }
                }

                GlassSurface {
                    id: nCard
                    property bool revealed: false

                    width: notifStack.width
                    height: nSlot.targetH
                    radius: 17
                    backdrop: frostedBackdrop
                    rootSurface: root
                    liveBackdrop: root.backdropLive
                    tintColor: nMa.containsMouse ? Qt.rgba(0.14, 0.14, 0.16, 0.34) : Qt.rgba(0.10, 0.10, 0.12, 0.28)
                    borderColor: Qt.rgba(1, 1, 1, nMa.containsMouse ? 0.34 : 0.24)
                    syncTick: root._layoutTick + nSlot.index * 0.001
                    opacity: root.entered && !root.exiting && !root.clearingNotifs && !nSlot.dismissing ? 1.0 : 0.0

                    transform: Translate {
                        id: nCardTx
                        x: root.exiting ? 34 : (root.entered ? 0 : 28)
                    }

                    Component.onCompleted: {
                        if (root.entered && !root.exiting) {
                            nCardEnterAnim.restart();
                        }
                    }

                    Connections {
                        target: root
                        function onEnteredChanged() {
                            if (root.entered && !root.exiting) nCardEnterAnim.restart();
                        }
                        function onExitingChanged() {
                            if (root.exiting) {
                                nCardEnterAnim.stop();
                                nCardExitAnim.restart();
                            }
                        }
                        function onClearingNotifsChanged() {
                            if (root.clearingNotifs) {
                                nCardEnterAnim.stop();
                                nCardWaveClearAnim.restart();
                            }
                        }
                    }

                    SequentialAnimation {
                        id: nCardEnterAnim
                        PauseAnimation { duration: 70 + nSlot.index * 35 }
                        ParallelAnimation {
                            NumberAnimation { target: nCardTx; property: "x"; from: 28; to: 0; duration: 380; easing.type: Easing.OutCubic }
                            NumberAnimation { target: nCard; property: "opacity"; from: 0.0; to: 1.0; duration: 320; easing.type: Easing.OutCubic }
                        }
                    }
                    ParallelAnimation {
                        id: nCardExitAnim
                        NumberAnimation { target: nCardTx; property: "x"; to: 34; duration: 220; easing.type: Easing.InCubic }
                        NumberAnimation { target: nCard; property: "opacity"; to: 0.0; duration: 190; easing.type: Easing.InCubic }
                    }
                    SequentialAnimation {
                        id: nCardWaveClearAnim
                        PauseAnimation { duration: nSlot.index * 35 }
                        ParallelAnimation {
                            NumberAnimation { target: nCardTx; property: "x"; to: 64; duration: 200; easing.type: Easing.InCubic }
                            NumberAnimation { target: nCard; property: "opacity"; to: 0.0; duration: 180; easing.type: Easing.InCubic }
                        }
                    }

                    Behavior on height { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 14
                        spacing: 11

                        // App icon squircle
                        ClippingRectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 34
                            height: 34
                            radius: 9
                            color: Qt.rgba(1, 1, 1, 0.12)

                            Icon {
                                anchors.centerIn: parent
                                name: "notifications"
                                size: 18
                                color: Qt.rgba(1, 1, 1, 0.85)
                                visible: nIconImg.status !== Image.Ready
                            }

                            Image {
                                id: nIconImg
                                anchors.fill: parent
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                smooth: true
                                sourceSize: Qt.size(68, 68)
                                source: {
                                    const n = nSlot.modelData;
                                    if (!n) return "";
                                    if (n.appIcon) {
                                        if (/^https?:\/\//i.test(n.appIcon)) return "";
                                        return n.appIcon.indexOf("/") >= 0 ? Paths.fileUrl(n.appIcon) : Quickshell.iconPath(n.appIcon, true);
                                    }
                                    if (n.image && Paths.isLocalMediaUrl(n.image)) return Paths.fileUrl(n.image);
                                    return "";
                                }
                            }
                        }

                        // App name, timestamp/close button, and privacy-masked or revealed subtitle
                        Column {
                            id: nTextCol
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 45
                            spacing: 2

                            Item {
                                width: parent.width
                                height: 18

                                Text {
                                    anchors.left: parent.left
                                    anchors.right: nRightSlot.left
                                    anchors.rightMargin: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    text: nSlot.modelData.appName || "System"
                                    color: "#FFFFFF"
                                    font.family: "SF Pro Display"
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                }

                                Item {
                                    id: nRightSlot
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: Math.max(20, nTimeTxt.implicitWidth)
                                    height: 20

                                    Text {
                                        id: nTimeTxt
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        opacity: (nMa.containsMouse || nCloseMa.containsMouse) ? 0.0 : 1.0
                                        Behavior on opacity { NumberAnimation { duration: 140 } }
                                        text: {
                                            void root._timeTick;
                                            return Lock.timeAgo(nSlot.modelData.time);
                                        }
                                        color: Qt.rgba(1, 1, 1, 0.56)
                                        font.family: "SF Pro Display"
                                        font.pixelSize: 11
                                        font.weight: Font.Normal
                                    }

                                    Rectangle {
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 20
                                        height: 20
                                        radius: 10
                                        opacity: (nMa.containsMouse || nCloseMa.containsMouse) ? 1.0 : 0.0
                                        Behavior on opacity { NumberAnimation { duration: 140 } }
                                        color: Qt.rgba(1, 1, 1, nCloseMa.containsMouse ? 0.28 : 0.14)

                                        Icon {
                                            anchors.centerIn: parent
                                            name: "close"
                                            size: 13
                                            color: "#FFFFFF"
                                        }

                                        MouseArea {
                                            id: nCloseMa
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                nSlot.dismissSingle();
                                                root.focusPassword();
                                            }
                                        }
                                    }
                                }
                            }

                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                maximumLineCount: nCard.revealed ? 3 : 1
                                wrapMode: nCard.revealed ? Text.Wrap : Text.NoWrap
                                textFormat: Text.PlainText
                                text: {
                                    if (!nCard.revealed) return "Notification";
                                    const s = nSlot.modelData.summary || "";
                                    const b = nSlot.modelData.body || "";
                                    if (s && b && s !== b) return s + " — " + b;
                                    return b || s || "Notification";
                                }
                                color: Qt.rgba(1, 1, 1, 0.72)
                                font.family: "SF Pro Display"
                                font.pixelSize: 12
                                font.weight: Font.Normal
                            }
                        }
                    }

                    MouseArea {
                        id: nMa
                        anchors.fill: parent
                        anchors.rightMargin: 36
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        cursorShape: Qt.PointingHandCursor
                        onClicked: mouse => {
                            if (mouse.button === Qt.RightButton) {
                                nSlot.dismissSingle();
                            } else {
                                nCard.revealed = !nCard.revealed;
                                root.scheduleGlassSync();
                            }
                            root.focusPassword();
                        }
                    }
                }
            }
        }
    }

    // ── 4. Top-Center macOS Date & Translucent Clock ──
    Item {
        id: clockBlock
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.showExpandedArt ? Math.round(root.height * 0.048) : Math.round(root.height * 0.056)
        width: Math.max(dateTxt.implicitWidth, timeTxt.implicitWidth) + 20
        height: dateTxt.implicitHeight + timeTxt.implicitHeight
        opacity: 0
        scale: 0.95

        transform: Translate {
            id: clockTx
            y: -26
        }

        Connections {
            target: root
            function onEnteredChanged() {
                if (root.entered && !root.exiting) clockEnterAnim.restart();
            }
            function onExitingChanged() {
                if (root.exiting) {
                    clockEnterAnim.stop();
                    clockExitAnim.restart();
                }
            }
        }

        SequentialAnimation {
            id: clockEnterAnim
            PauseAnimation { duration: 40 }
            ParallelAnimation {
                NumberAnimation { target: clockTx; property: "y"; to: 0; duration: 420; easing.type: Easing.OutCubic }
                NumberAnimation { target: clockBlock; property: "scale"; to: 1.0; duration: 420; easing.type: Easing.OutCubic }
                NumberAnimation { target: clockBlock; property: "opacity"; to: 1.0; duration: 340; easing.type: Easing.OutCubic }
            }
        }
        ParallelAnimation {
            id: clockExitAnim
            NumberAnimation { target: clockTx; property: "y"; to: -28; duration: 250; easing.type: Easing.InCubic }
            NumberAnimation { target: clockBlock; property: "scale"; to: 1.04; duration: 250; easing.type: Easing.InCubic }
            NumberAnimation { target: clockBlock; property: "opacity"; to: 0.0; duration: 210; easing.type: Easing.InCubic }
        }

        Behavior on y { NumberAnimation { duration: 460; easing.type: Easing.InOutCubic } }

        Column {
            id: clockCol
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: -6

            // Subtle soft shadow behind clock (baked once on inner column)
            layer.enabled: true
            layer.effect: MultiEffect {
                shadowEnabled: true
                shadowColor: Qt.rgba(0, 0, 0, 0.28)
                shadowBlur: 0.45
                shadowVerticalOffset: 4
            }

            Text {
                id: dateTxt
                anchors.horizontalCenter: parent.horizontalCenter
                text: Clock.date.toLocaleDateString(Qt.locale("en_US"), "dddd, MMMM d")
                color: Qt.rgba(1, 1, 1, 0.90)
                font.family: "SF Pro Display"
                font.pixelSize: root.showExpandedArt ? 18 : 21
                font.weight: Font.Medium
                Behavior on font.pixelSize { NumberAnimation { duration: 420; easing.type: Easing.InOutCubic } }
            }

            // Smooth GPU-scaled clock (116px in compact mode -> ~74px in expanded album art mode)
            Item {
                anchors.horizontalCenter: parent.horizontalCenter
                width: timeTxt.implicitWidth
                height: timeTxt.implicitHeight * timeTxt.scale

                Text {
                    id: timeTxt
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    text: Qt.formatTime(Clock.date, "H:mm")
                    color: Qt.rgba(1, 1, 1, 0.78)
                    font.family: "SF Pro Display"
                    font.pixelSize: 116
                    font.weight: Font.DemiBold
                    font.letterSpacing: -3
                    transformOrigin: Item.Top
                    scale: root.showExpandedArt ? 0.64 : 1.0
                    Behavior on scale { NumberAnimation { duration: 460; easing.type: Easing.InOutCubic } }
                }
            }
        }
    }

    // ── 5 & 6. Center Media Stack + Bottom-Center User Auth Block ──
    Column {
        id: bottomStack
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 28
        spacing: root.showExpandedArt ? 20 : 26
        Behavior on spacing { NumberAnimation { duration: 420; easing.type: Easing.InOutCubic } }

        // ── Media Stack (Expanded Album Art + Frosted Media Controls Card) ──
        Column {
            id: mediaSection
            visible: root.hasMedia
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root.showExpandedArt ? 18 : 0
            opacity: 0
            scale: 0.96
            Behavior on spacing { NumberAnimation { duration: 420; easing.type: Easing.InOutCubic } }

            transform: Translate {
                id: mediaTx
                y: 24
            }

            Connections {
                target: root
                function onEnteredChanged() {
                    if (root.entered && !root.exiting) mediaEnterAnim.restart();
                }
                function onExitingChanged() {
                    if (root.exiting) {
                        mediaEnterAnim.stop();
                        mediaExitAnim.restart();
                    }
                }
            }

            SequentialAnimation {
                id: mediaEnterAnim
                PauseAnimation { duration: 90 }
                ParallelAnimation {
                    NumberAnimation { target: mediaTx; property: "y"; to: 0; duration: 420; easing.type: Easing.OutCubic }
                    NumberAnimation { target: mediaSection; property: "scale"; to: 1.0; duration: 420; easing.type: Easing.OutCubic }
                    NumberAnimation { target: mediaSection; property: "opacity"; to: 1.0; duration: 340; easing.type: Easing.OutCubic }
                }
            }
            ParallelAnimation {
                id: mediaExitAnim
                NumberAnimation { target: mediaTx; property: "y"; to: 22; duration: 240; easing.type: Easing.InCubic }
                NumberAnimation { target: mediaSection; property: "scale"; to: 0.95; duration: 240; easing.type: Easing.InCubic }
                NumberAnimation { target: mediaSection; property: "opacity"; to: 0.0; duration: 200; easing.type: Easing.InCubic }
            }

            // Large Expanded Album Art Cover (Screenshot 1)
            Item {
                id: expandedArtWrapper
                anchors.horizontalCenter: parent.horizontalCenter
                width: root.artSize
                height: root.showExpandedArt ? root.artSize : 0
                opacity: root.showExpandedArt ? 1.0 : 0.0
                scale: root.showExpandedArt ? 1.0 : 0.84
                visible: height > 1

                Behavior on height { NumberAnimation { duration: 460; easing.type: Easing.InOutCubic } }
                Behavior on opacity { NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 460; easing.type: Easing.OutCubic } }

                // Soft deep drop shadow behind album cover
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -8
                    anchors.topMargin: 2
                    anchors.bottomMargin: -14
                    radius: 30
                    color: Qt.rgba(0, 0, 0, 0.16)
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -3
                    anchors.topMargin: 0
                    anchors.bottomMargin: -6
                    radius: 25
                    color: Qt.rgba(0, 0, 0, 0.22)
                }

                ClippingRectangle {
                    anchors.fill: parent
                    radius: 22
                    color: Qt.rgba(0.12, 0.12, 0.14, 0.65)

                    Icon {
                        anchors.centerIn: parent
                        name: "music_note"
                        size: 72
                        color: Qt.rgba(1, 1, 1, 0.25)
                        visible: bigArtImg.status !== Image.Ready
                    }

                    Image {
                        id: bigArtImg
                        anchors.fill: parent
                        source: root.artUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        smooth: true
                        cache: true
                    }

                    // Click cover to collapse back to compact wallpaper view
                    MouseArea {
                        anchors.fill: parent
                        visible: !Lock.lyricsOpen
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Lock.toggleMediaExpanded();
                            root.focusPassword();
                        }
                    }

                    // Optional Lyrics Overlay when lyrics button is active
                    Rectangle {
                        anchors.fill: parent
                        color: Qt.rgba(0.06, 0.06, 0.08, 0.78)
                        opacity: Lock.lyricsOpen ? 1.0 : 0.0
                        visible: opacity > 0.01
                        Behavior on opacity { NumberAnimation { duration: 220 } }

                        Flickable {
                            anchors.fill: parent
                            anchors.margins: 18
                            anchors.topMargin: 36
                            contentWidth: width
                            contentHeight: lyricsBody.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            Text {
                                id: lyricsBody
                                width: parent.width
                                wrapMode: Text.Wrap
                                horizontalAlignment: Text.AlignHCenter
                                textFormat: Text.PlainText
                                text: Lock.lyricsLoading
                                    ? "Loading lyrics..."
                                    : (Lock.lyricsText !== "" ? Lock.lyricsText : "No lyrics found for this track")
                                color: Lock.lyricsText !== "" ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.56)
                                font.family: "SF Pro Display"
                                font.pixelSize: 14
                                font.weight: Font.Medium
                                lineHeight: 1.45
                            }
                        }

                        // Close lyrics button
                        Item {
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 10
                            width: 26
                            height: 26

                            Rectangle {
                                anchors.fill: parent
                                radius: 13
                                color: Qt.rgba(1, 1, 1, lyricsCloseMa.containsMouse ? 0.22 : 0.12)
                            }
                            Icon {
                                anchors.centerIn: parent
                                name: "close"
                                size: 15
                                color: "#FFFFFF"
                            }
                            MouseArea {
                                id: lyricsCloseMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Lock.lyricsOpen = false;
                                    root.focusPassword();
                                }
                            }
                        }
                    }
                }

                // Crisp specular edge highlight
                Rectangle {
                    anchors.fill: parent
                    radius: 22
                    color: "transparent"
                    border.width: 1
                    border.color: Qt.rgba(1, 1, 1, 0.20)
                }
            }

            // Frosted Media Controls Card (both Compact & Expanded states)
            GlassSurface {
                id: mediaCard
                anchors.horizontalCenter: parent.horizontalCenter
                width: root.mediaCardW
                height: root.showExpandedArt ? 128 : 138
                radius: 22
                backdrop: frostedBackdrop
                rootSurface: root
                liveBackdrop: root.backdropLive
                tintColor: Qt.rgba(0.10, 0.10, 0.12, 0.28)
                borderColor: Qt.rgba(1, 1, 1, 0.28)
                syncTick: root._layoutTick

                Behavior on height { NumberAnimation { duration: 360; easing.type: Easing.InOutCubic } }

                readonly property var player: Media.player
                readonly property real pos: (player && player.position) ? player.position : 0
                readonly property real len: (player && player.length) ? player.length : 0
                readonly property real rem: Math.max(0, len - pos)

                // Volume scroll on media card
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    onWheel: w => Audio.step(w.angleDelta.y > 0 ? 0.03 : -0.03)
                }

                Column {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    anchors.topMargin: root.showExpandedArt ? 8 : 14
                    anchors.bottomMargin: 12
                    spacing: root.showExpandedArt ? 8 : 10

                    // ── Header A: Expanded Mode (top grabber pill + centered title & artist) ──
                    Column {
                        visible: root.showExpandedArt
                        width: parent.width
                        spacing: 4

                        // Subtle collapse grabber pill
                        Item {
                            width: parent.width
                            height: 10
                            Rectangle {
                                anchors.centerIn: parent
                                width: 32
                                height: 3.5
                                radius: 2
                                color: Qt.rgba(1, 1, 1, grabMa.containsMouse ? 0.58 : 0.34)
                                Behavior on color { ColorAnimation { duration: 140 } }
                            }
                            MouseArea {
                                id: grabMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Lock.toggleMediaExpanded();
                                    root.focusPassword();
                                }
                            }
                        }

                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: Media.trackTitle
                            color: "#FFFFFF"
                            font.family: "SF Pro Display"
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }

                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: Media.trackArtist
                            color: Qt.rgba(1, 1, 1, 0.66)
                            font.family: "SF Pro Display"
                            font.pixelSize: 12
                            font.weight: Font.Normal
                        }
                    }

                    // ── Header B: Compact Mode (clickable 46x46 album art + left-aligned title & artist) ──
                    Item {
                        visible: !root.showExpandedArt
                        width: parent.width
                        height: 46

                        ClippingRectangle {
                            id: smallArt
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            width: 46
                            height: 46
                            radius: 10
                            color: Qt.rgba(1, 1, 1, 0.12)
                            scale: smallArtMa.pressed ? 0.94 : (smallArtMa.containsMouse ? 1.05 : 1.0)
                            Behavior on scale { Spring { epsilon: 0.01 } }

                            Icon {
                                anchors.centerIn: parent
                                name: "music_note"
                                size: 20
                                color: Qt.rgba(1, 1, 1, 0.50)
                                visible: smallArtImg.status !== Image.Ready
                            }

                            Image {
                                id: smallArtImg
                                anchors.fill: parent
                                source: root.artUrl
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                smooth: true
                                cache: true
                                sourceSize: Qt.size(112, 112)
                            }

                            Rectangle {
                                anchors.fill: parent
                                radius: 10
                                color: "transparent"
                                border.width: 1
                                border.color: Qt.rgba(1, 1, 1, smallArtMa.containsMouse ? 0.36 : 0.16)
                            }

                            MouseArea {
                                id: smallArtMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Lock.toggleMediaExpanded();
                                    root.focusPassword();
                                }
                            }
                        }

                        Column {
                            anchors.left: smallArt.right
                            anchors.leftMargin: 12
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2

                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: Media.trackTitle
                                color: "#FFFFFF"
                                font.family: "SF Pro Display"
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                            }

                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: Media.trackArtist
                                color: Qt.rgba(1, 1, 1, 0.66)
                                font.family: "SF Pro Display"
                                font.pixelSize: 12
                                font.weight: Font.Normal
                            }
                        }
                    }

                    // ── Progress Bar Row (0:00  ●━━━━━━━━  -3:21) ──
                    Item {
                        width: parent.width
                        height: 16

                        Text {
                            id: elapsedTxt
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: Media.fmt(mediaCard.pos)
                            color: Qt.rgba(1, 1, 1, 0.60)
                            font.family: "SF Pro Display"
                            font.pixelSize: 11
                            font.features: { "tnum": 1 }
                        }

                        Item {
                            id: seekArea
                            anchors.left: elapsedTxt.right
                            anchors.leftMargin: 8
                            anchors.right: remTxt.left
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            height: 16

                            readonly property real ratio: mediaCard.len > 0
                                ? Math.max(0, Math.min(1, mediaCard.pos / mediaCard.len))
                                : 0
                            readonly property bool canSeek: mediaCard.player ? Boolean(mediaCard.player.canSeek) : false

                            // Track background
                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                height: seekMa.containsMouse || seekMa.pressed ? 4 : 3
                                radius: height / 2
                                color: Qt.rgba(1, 1, 1, 0.22)
                                Behavior on height { NumberAnimation { duration: 120 } }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: Math.max(0, parent.width * seekArea.ratio)
                                    radius: height / 2
                                    color: Qt.rgba(1, 1, 1, 0.88)
                                }
                            }

                            // Crisp white circular thumb knob
                            Rectangle {
                                readonly property real sz: (seekMa.containsMouse || seekMa.pressed) ? 9 : 7
                                width: sz
                                height: sz
                                radius: sz / 2
                                color: "#FFFFFF"
                                anchors.verticalCenter: parent.verticalCenter
                                x: Math.max(0, Math.min(parent.width - width, parent.width * seekArea.ratio - width / 2))
                                Behavior on width { NumberAnimation { duration: 120 } }
                                Behavior on height { NumberAnimation { duration: 120 } }
                            }

                            MouseArea {
                                id: seekMa
                                anchors.fill: parent
                                hoverEnabled: true
                                enabled: seekArea.canSeek
                                cursorShape: seekArea.canSeek ? Qt.PointingHandCursor : Qt.ArrowCursor

                                function applySeek(mx) {
                                    if (!mediaCard.player || mediaCard.len <= 0 || seekArea.width <= 0) return;
                                    const v = Math.max(0, Math.min(1, mx / seekArea.width));
                                    mediaCard.player.position = v * mediaCard.len;
                                }

                                onPressed: m => applySeek(m.x)
                                onPositionChanged: m => { if (pressed) applySeek(m.x); }
                                onReleased: root.focusPassword()
                            }
                        }

                        Text {
                            id: remTxt
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: "-" + Media.fmt(mediaCard.rem)
                            color: Qt.rgba(1, 1, 1, 0.60)
                            font.family: "SF Pro Display"
                            font.pixelSize: 11
                            font.features: { "tnum": 1 }
                        }
                    }

                    // ── Playback Controls Row (<<  ▶  >>   [lyrics]) ──
                    Item {
                        width: parent.width
                        height: 30

                        Row {
                            anchors.centerIn: parent
                            spacing: 26

                            // Previous
                            Item {
                                width: 30
                                height: 30
                                anchors.verticalCenter: parent.verticalCenter
                                scale: prevMa.pressed ? 0.86 : (prevMa.containsMouse ? 1.12 : 1.0)
                                Behavior on scale { Spring { epsilon: 0.01 } }

                                Icon {
                                    anchors.centerIn: parent
                                    name: "fast_rewind"
                                    size: 22
                                    color: Qt.rgba(1, 1, 1, prevMa.containsMouse ? 1.0 : 0.88)
                                }
                                MouseArea {
                                    id: prevMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        Media.prev();
                                        root.focusPassword();
                                    }
                                }
                            }

                            // Play / Pause
                            Item {
                                width: 34
                                height: 30
                                anchors.verticalCenter: parent.verticalCenter
                                scale: playMa.pressed ? 0.86 : (playMa.containsMouse ? 1.12 : 1.0)
                                Behavior on scale { Spring { epsilon: 0.01 } }

                                Icon {
                                    anchors.centerIn: parent
                                    name: Media.playing ? "pause" : "play_arrow"
                                    size: 28
                                    color: "#FFFFFF"
                                }
                                MouseArea {
                                    id: playMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        Media.togglePlay();
                                        root.focusPassword();
                                    }
                                }
                            }

                            // Next
                            Item {
                                width: 30
                                height: 30
                                anchors.verticalCenter: parent.verticalCenter
                                scale: nextMa.pressed ? 0.86 : (nextMa.containsMouse ? 1.12 : 1.0)
                                Behavior on scale { Spring { epsilon: 0.01 } }

                                Icon {
                                    anchors.centerIn: parent
                                    name: "fast_forward"
                                    size: 22
                                    color: Qt.rgba(1, 1, 1, nextMa.containsMouse ? 1.0 : 0.88)
                                }
                                MouseArea {
                                    id: nextMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        Media.next();
                                        root.focusPassword();
                                    }
                                }
                            }
                        }

                        // Lyrics / Quote toggle button (far right, matching screenshot)
                        Rectangle {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: 28
                            height: 28
                            radius: 9
                            color: Lock.lyricsOpen
                                ? Qt.rgba(1, 1, 1, 0.24)
                                : (lyricsMa.containsMouse ? Qt.rgba(1, 1, 1, 0.12) : "transparent")
                            scale: lyricsMa.pressed ? 0.88 : 1.0
                            Behavior on scale { Spring { epsilon: 0.01 } }
                            Behavior on color { ColorAnimation { duration: 140 } }

                            Icon {
                                anchors.centerIn: parent
                                name: "lyrics"
                                size: 17
                                color: Qt.rgba(1, 1, 1, (Lock.lyricsOpen || lyricsMa.containsMouse) ? 1.0 : 0.78)
                            }
                            MouseArea {
                                id: lyricsMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Lock.toggleLyrics();
                                    root.focusPassword();
                                }
                            }
                        }
                    }
                }
            }
        }

        // ── Bottom-Center User Avatar, Username & Password Input Pill ──
        Column {
            id: authSection
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 8
            opacity: 0
            scale: 0.95

            transform: Translate {
                id: authTx
                y: 32
            }

            Connections {
                target: root
                function onEnteredChanged() {
                    if (root.entered && !root.exiting) authEnterAnim.restart();
                }
                function onExitingChanged() {
                    if (root.exiting) {
                        authEnterAnim.stop();
                        authExitAnim.restart();
                    }
                }
            }

            SequentialAnimation {
                id: authEnterAnim
                PauseAnimation { duration: 120 }
                ParallelAnimation {
                    NumberAnimation { target: authTx; property: "y"; to: 0; duration: 420; easing.type: Easing.OutCubic }
                    NumberAnimation { target: authSection; property: "scale"; to: 1.0; duration: 420; easing.type: Easing.OutCubic }
                    NumberAnimation { target: authSection; property: "opacity"; to: 1.0; duration: 340; easing.type: Easing.OutCubic }
                }
            }
            ParallelAnimation {
                id: authExitAnim
                NumberAnimation { target: authTx; property: "y"; to: 30; duration: 250; easing.type: Easing.InCubic }
                NumberAnimation { target: authSection; property: "scale"; to: 0.94; duration: 250; easing.type: Easing.InCubic }
                NumberAnimation { target: authSection; property: "opacity"; to: 0.0; duration: 210; easing.type: Easing.InCubic }
            }

            // Frosted circular user avatar (or initial letter like "C" in screenshots)
            GlassSurface {
                id: avatarCircle
                anchors.horizontalCenter: parent.horizontalCenter
                width: 64
                height: 64
                radius: 32
                backdrop: frostedBackdrop
                rootSurface: root
                liveBackdrop: root.backdropLive
                tintColor: Qt.rgba(1, 1, 1, 0.26)
                borderColor: Qt.rgba(1, 1, 1, 0.34)
                sheenOpacity: 0.65
                syncTick: root._layoutTick

                Image {
                    id: avatarImg
                    anchors.fill: parent
                    source: Lock.avatarUrl
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    smooth: true
                    visible: status === Image.Ready && Lock.avatarUrl !== ""
                }

                Text {
                    anchors.centerIn: parent
                    visible: !avatarImg.visible
                    text: Lock.userInitial
                    color: Qt.rgba(0.08, 0.08, 0.10, 0.84)
                    font.family: "SF Pro Display"
                    font.pixelSize: 28
                    font.weight: Font.Medium
                }
            }

            // Username
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: Lock.username
                color: Qt.rgba(1, 1, 1, 0.94)
                font.family: "SF Pro Display"
                font.pixelSize: 14
                font.weight: Font.Medium
            }

            // Frosted Password Input Pill (with shake animation on auth failure) + prominent layout badge
            Item {
                id: pwRowContainer
                anchors.horizontalCenter: parent.horizontalCenter
                width: 220
                height: 34

                Item {
                    id: pwPillWrapper
                    anchors.fill: parent

                    transform: Translate {
                        id: shakeTx
                        x: 0
                    }

                    SequentialAnimation {
                        id: shakeAnim
                        NumberAnimation { target: shakeTx; property: "x"; to: -10; duration: 48; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: shakeTx; property: "x"; to: 10; duration: 64; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: shakeTx; property: "x"; to: -7; duration: 56; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: shakeTx; property: "x"; to: 7; duration: 56; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: shakeTx; property: "x"; to: -3; duration: 44; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: shakeTx; property: "x"; to: 0; duration: 44; easing.type: Easing.OutQuad }
                    }

                    GlassSurface {
                        id: pwPill
                        anchors.fill: parent
                        radius: 17
                        backdrop: frostedBackdrop
                        rootSurface: root
                        liveBackdrop: root.backdropLive
                        tintColor: Qt.rgba(0.14, 0.14, 0.16, 0.28)
                    borderColor: Lock.errorMessage !== ""
                        ? Qt.rgba(1.0, 0.44, 0.40, 0.78)
                        : (pwInput.activeFocus ? Qt.rgba(1, 1, 1, 0.44) : Qt.rgba(1, 1, 1, 0.30))
                    syncTick: root._layoutTick

                    // Placeholder text
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 15
                        anchors.verticalCenter: parent.verticalCenter
                        visible: pwInput.text.length === 0
                        text: "Enter Password"
                        color: Qt.rgba(1, 1, 1, 0.58)
                        font.family: "SF Pro Display"
                        font.pixelSize: 13
                        font.weight: Font.Normal
                    }

                    TextInput {
                        id: pwInput
                        anchors.left: parent.left
                        anchors.leftMargin: 15
                        anchors.right: submitSlot.left
                        anchors.rightMargin: 6
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        verticalAlignment: TextInput.AlignVCenter
                        echoMode: TextInput.Password
                        passwordCharacter: "•"
                        color: "#FFFFFF"
                        selectionColor: Qt.rgba(1, 1, 1, 0.28)
                        selectedTextColor: "#FFFFFF"
                        font.family: "SF Pro Display"
                        font.pixelSize: 13
                        clip: true
                        focus: true
                        enabled: !Lock.authenticating && !Lock.unlocking
                        text: Lock.password

                        cursorDelegate: Rectangle {
                            width: 1.5
                            color: Qt.rgba(1, 1, 1, 0.85)
                            visible: pwInput.activeFocus && pwInput.text.length > 0 && !Lock.authenticating
                        }

                        onTextEdited: {
                            Lock.password = text;
                            if (Lock.errorMessage !== "")
                                Lock.errorMessage = "";
                        }

                        onAccepted: Lock.submit()

                        Keys.onEscapePressed: {
                            if (Lock.password.length > 0) {
                                Lock.password = "";
                                Lock.errorMessage = "";
                            } else if (Lock.lyricsOpen) {
                                Lock.lyricsOpen = false;
                            } else if (Lock.mediaExpanded) {
                                Lock.mediaExpanded = false;
                            }
                        }
                    }

                    // Right slot inside pill: loading indicator or submit arrow
                    Item {
                        id: submitSlot
                        anchors.right: parent.right
                        anchors.rightMargin: 5
                        anchors.verticalCenter: parent.verticalCenter
                        width: 24
                        height: 24

                        // Loading spinner while PAM authenticates
                        Item {
                            anchors.centerIn: parent
                            width: 16
                            height: 16
                            visible: Lock.authenticating

                            Icon {
                                anchors.centerIn: parent
                                name: "progress_activity"
                                size: 16
                                color: Qt.rgba(1, 1, 1, 0.85)

                                RotationAnimator on rotation {
                                    from: 0
                                    to: 360
                                    duration: 900
                                    loops: Animation.Infinite
                                    running: Lock.authenticating
                                }
                            }
                        }

                        // Submit arrow button when password is entered
                        Rectangle {
                            anchors.centerIn: parent
                            width: 22
                            height: 22
                            radius: 11
                            visible: !Lock.authenticating && Lock.password.length > 0
                            color: Qt.rgba(1, 1, 1, submitMa.containsMouse ? 0.30 : 0.18)
                            scale: submitMa.pressed ? 0.90 : 1.0
                            Behavior on scale { Spring { epsilon: 0.01 } }

                            Icon {
                                anchors.centerIn: parent
                                name: "arrow_forward"
                                size: 13
                                color: "#FFFFFF"
                            }

                            MouseArea {
                                id: submitMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: Lock.submit()
                            }
                        }
                    }
                }

                // Prominent clickable keyboard layout badge (EN / RU) beside password pill
                GlassSurface {
                    id: langBadge
                    visible: Keyboard.shortCode !== ""
                    anchors.left: pwPillWrapper.right
                    anchors.leftMargin: 8
                    anchors.verticalCenter: pwPillWrapper.verticalCenter
                    width: 44
                    height: 34
                    radius: 17
                    backdrop: frostedBackdrop
                    rootSurface: root
                    liveBackdrop: root.backdropLive
                    tintColor: langMa.containsMouse ? Qt.rgba(0.18, 0.18, 0.22, 0.38) : Qt.rgba(0.14, 0.14, 0.16, 0.28)
                    borderColor: Qt.rgba(1, 1, 1, langMa.containsMouse ? 0.42 : 0.28)
                    syncTick: root._layoutTick
                    scale: langMa.pressed ? 0.93 : 1.0
                    Behavior on scale { Spring { epsilon: 0.01 } }

                    Text {
                        anchors.centerIn: parent
                        text: Keyboard.shortCode
                        color: "#FFFFFF"
                        font.family: "SF Pro Display"
                        font.pixelSize: 12
                        font.weight: Font.Bold
                    }

                    MouseArea {
                        id: langMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Keyboard.next();
                            root.focusPassword();
                        }
                    }
                }

                // Frosted Caps Lock badge to the left of password pill (hidden when Caps Off after 1.2s toast)
                GlassSurface {
                    id: capsBadge
                    readonly property bool activeOn: Keyboard.capsLock
                    readonly property bool shown: activeOn || root.capsOffToast
                    visible: opacity > 0.01
                    opacity: shown ? 1.0 : 0.0
                    scale: shown ? 1.0 : 0.88
                    anchors.right: pwPillWrapper.left
                    anchors.rightMargin: 8
                    anchors.verticalCenter: pwPillWrapper.verticalCenter
                    width: capsRow.implicitWidth + 20
                    height: 34
                    radius: 17
                    backdrop: frostedBackdrop
                    rootSurface: root
                    liveBackdrop: root.backdropLive
                    tintColor: activeOn
                        ? Qt.rgba(0.28, 0.22, 0.04, 0.42)
                        : Qt.rgba(0.14, 0.14, 0.16, 0.30)
                    borderColor: activeOn
                        ? Qt.rgba(1.0, 0.84, 0.04, 0.65)
                        : Qt.rgba(1, 1, 1, 0.28)
                    syncTick: root._layoutTick

                    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
                    Behavior on scale { Spring { epsilon: 0.01 } }
                    Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

                    Row {
                        id: capsRow
                        anchors.centerIn: parent
                        spacing: 5

                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "keyboard_capslock"
                            size: 15
                            color: capsBadge.activeOn ? "#FFD60A" : Qt.rgba(1, 1, 1, 0.78)
                        }

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: capsBadge.activeOn ? "CAPS" : "CAPS OFF"
                            color: capsBadge.activeOn ? "#FFD60A" : Qt.rgba(1, 1, 1, 0.86)
                            font.family: "SF Pro Display"
                            font.pixelSize: 11
                            font.weight: Font.Bold
                        }
                    }
                }
            }

            // Helper / error text below pill
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: text !== ""
                text: {
                    if (Lock.authenticating) return "Unlocking...";
                    if (Lock.errorMessage !== "") return Lock.errorMessage;
                    return "";
                }
                color: Lock.errorMessage !== "" ? "#FF7B73" : Qt.rgba(1, 1, 1, 0.68)
                font.family: "SF Pro Display"
                font.pixelSize: 11
                font.weight: Font.Normal
                Behavior on color { ColorAnimation { duration: 160 } }
            }
        }
    }
}
}
