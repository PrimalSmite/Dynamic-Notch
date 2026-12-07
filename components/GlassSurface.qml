import QtQuick
import Quickshell.Widgets

// Frosted macOS Liquid Glass surface sampling a shared pre-blurred full-screen backdrop.
Item {
    id: root

    property Item backdrop: null
    property Item rootSurface: null
    property real radius: 22
    property color tintColor: Qt.rgba(0.10, 0.10, 0.12, 0.26)
    property color borderColor: Qt.rgba(1, 1, 1, 0.28)
    property real borderWidth: 1
    property real sheenOpacity: 1.0
    property bool shadowEnabled: true
    property bool liveBackdrop: true
    property real syncTick: 0

    default property alias contentData: innerContent.data

    property real _srcX: 0
    property real _srcY: 0

    function refreshBackdrop() {
        if (glassSample) glassSample.scheduleUpdate();
    }

    function syncBackdrop() {
        if (!rootSurface || !backdrop || width <= 0 || height <= 0) return;
        const pt = root.mapToItem(rootSurface, 0, 0);
        if (isFinite(pt.x) && isFinite(pt.y)) {
            _srcX = pt.x;
            _srcY = pt.y;
        }
    }

    onXChanged: syncBackdrop()
    onYChanged: syncBackdrop()
    onWidthChanged: syncBackdrop()
    onHeightChanged: syncBackdrop()
    onVisibleChanged: if (visible) Qt.callLater(syncBackdrop)
    onSyncTickChanged: syncBackdrop()
    onRootSurfaceChanged: Qt.callLater(syncBackdrop)
    onBackdropChanged: Qt.callLater(syncBackdrop)
    Component.onCompleted: Qt.callLater(syncBackdrop)

    // Soft ambient shadow layers (lightweight, zero extra FBO passes)
    Rectangle {
        visible: root.shadowEnabled
        anchors.fill: parent
        anchors.margins: -5
        anchors.topMargin: -1
        anchors.bottomMargin: -9
        radius: root.radius + 5
        color: Qt.rgba(0, 0, 0, 0.10)
    }
    Rectangle {
        visible: root.shadowEnabled
        anchors.fill: parent
        anchors.margins: -2
        anchors.topMargin: 0
        anchors.bottomMargin: -4
        radius: root.radius + 2
        color: Qt.rgba(0, 0, 0, 0.14)
    }

    ClippingRectangle {
        id: clipBox
        anchors.fill: parent
        radius: root.radius
        color: "transparent"

        // Sample the exact pixels of the pre-blurred backdrop directly behind this card
        ShaderEffectSource {
            id: glassSample
            anchors.fill: parent
            visible: root.backdrop !== null
            sourceItem: root.backdrop
            live: root.liveBackdrop
            smooth: true
            sourceRect: Qt.rect(root._srcX, root._srcY, Math.max(1, root.width), Math.max(1, root.height))
        }

        // Frosted glass tint
        Rectangle {
            anchors.fill: parent
            color: root.tintColor
        }

        // Subtle Liquid Glass top/bottom specular highlight
        Rectangle {
            anchors.fill: parent
            opacity: root.sheenOpacity
            gradient: Gradient {
                GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0.15) }
                GradientStop { position: 0.28; color: Qt.rgba(1, 1, 1, 0.04) }
                GradientStop { position: 0.78; color: Qt.rgba(1, 1, 1, 0.0) }
                GradientStop { position: 1.0; color: Qt.rgba(1, 1, 1, 0.06) }
            }
        }

        Item {
            id: innerContent
            anchors.fill: parent
        }
    }

    // Crisp specular glass rim
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: "transparent"
        border.width: root.borderWidth
        border.color: root.borderColor
        Behavior on border.color { ColorAnimation { duration: 160 } }
    }
}
