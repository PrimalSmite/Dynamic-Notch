import QtQuick
import Quickshell.Services.Pipewire
import Quickshell.Widgets
import qs.services

// iOS Dynamic Island style Media Player card:
// - Top row: album art, bold title + artist, 4-band AudioWave
// - Middle row: elapsed time | capsule progress bar | -remaining time
// - Bottom row: favorite star | fast_rewind | play/pause | fast_forward | audio output sink selector
// - Expandable PipeWire audio output sink list
Rectangle {
    id: root
    readonly property var player: Media.player
    property bool sinkMenuOpen: false
    property bool starred: false

    readonly property var sinks: Pipewire.nodes
        ? Pipewire.nodes.values.filter(n => n.isSink && !n.isStream && n.audio)
        : []

    PwObjectTracker { objects: root.sinks }

    implicitWidth: Theme.px(350)
    implicitHeight: mainCol.implicitHeight + Theme.px(16)
    radius: Theme.px(20)
    color: "#000000"
    clip: true

    Behavior on implicitHeight { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

    Component.onCompleted: Media.activeConsumers++
    Component.onDestruction: Media.activeConsumers--

    function cleanSinkName(n) {
        if (!n) return "Audio Output";
        let s = n.description || n.nickname || n.name || "";
        s = s.replace(/\s+(Analog|Digital)\s+Stereo.*$/i, "")
             .replace(/\s+IEC958.*$/i, "")
             .replace(/\s*\([^)]*Controller[^)]*\)/gi, "")
             .trim();
        return s || "Audio Output";
    }

    function sinkIcon(n) {
        if (!n) return "volume_up";
        const name = ((n.description || "") + " " + (n.name || "")).toLowerCase();
        if (name.indexOf("headphone") !== -1 || name.indexOf("headset") !== -1 || name.indexOf("buds") !== -1)
            return "headphones";
        if (name.indexOf("hdmi") !== -1 || name.indexOf("displayport") !== -1 || name.indexOf("tv") !== -1)
            return "tv";
        return "speaker";
    }

    function isDefaultSink(n) {
        if (!n || !Audio.sink) return false;
        return n.id === Audio.sink.id || n.name === Audio.sink.name;
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        onWheel: w => Audio.step(w.angleDelta.y > 0 ? 0.03 : -0.03)
    }

    Column {
        id: mainCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.px(8)
        spacing: Theme.px(8)

        // ── 1. Top Row: Album Art + Track Title/Artist + AudioWave ──
        Item {
            width: parent.width
            height: Theme.px(50)

            ClippingRectangle {
                id: artBox
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.px(50)
                height: Theme.px(50)
                radius: Theme.px(12)
                color: Qt.rgba(1, 1, 1, 0.08)

                Icon {
                    anchors.centerIn: parent
                    name: "music_note"
                    size: Theme.px(22)
                    color: Theme.text3
                }

                Image {
                    anchors.fill: parent
                    source: Media.trackArtUrl !== "" ? Media.trackArtUrl : ((root.player && root.player.trackArtUrl) ? root.player.trackArtUrl : "")
                    cache: true
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    sourceSize: Qt.size(112, 112)
                    visible: status === Image.Ready && source !== ""
                }
            }

            Column {
                anchors.left: artBox.right
                anchors.leftMargin: Theme.px(12)
                anchors.right: waveBox.left
                anchors.rightMargin: Theme.px(10)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(2)

                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: Media.trackTitle !== "" ? Media.trackTitle : ((root.player && root.player.trackTitle) ? root.player.trackTitle : "No media playing")
                    color: "#FFFFFF"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(14)
                    font.weight: Font.Bold
                }

                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: Media.trackArtist !== "" ? Media.trackArtist : (root.player ? (root.player.trackArtist || root.player.identity) : "")
                    color: Qt.rgba(1, 1, 1, 0.58)
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(12)
                }
            }

            AudioWave {
                id: waveBox
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                active: root.visible && Media.playing
                color: Media.trackAccent
            }
        }

        // ── 2. Middle Row: Elapsed | Capsule Progress Bar | -Remaining ──
        Item {
            width: parent.width
            height: Theme.px(18)

            readonly property real pos: (root.player && root.player.position) ? root.player.position : 0
            readonly property real len: (root.player && root.player.length) ? root.player.length : 0
            readonly property real rem: Math.max(0, len - pos)

            Text {
                id: elapsedTxt
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: Media.fmt(parent.pos)
                color: Qt.rgba(1, 1, 1, 0.52)
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(10.5)
                font.features: { "tnum": 1 }
            }

            Bar {
                anchors.left: elapsedTxt.right
                anchors.leftMargin: Theme.px(8)
                anchors.right: remTxt.left
                anchors.rightMargin: Theme.px(8)
                anchors.verticalCenter: parent.verticalCenter
                height: Theme.px(6)
                tint: Qt.rgba(1, 1, 1, 0.62)
                value: parent.len > 0 ? (parent.pos / parent.len) : 0
                interactive: root.player ? root.player.canSeek : false
                onMoved: v => {
                    if (root.player && root.player.length > 0 && isFinite(v))
                        root.player.position = v * root.player.length;
                }
            }

            Text {
                id: remTxt
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: "-" + Media.fmt(parent.rem)
                color: Qt.rgba(1, 1, 1, 0.52)
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(10.5)
                font.features: { "tnum": 1 }
            }
        }

        // ── 3. Bottom Row: Star | Rewind | Play/Pause | Forward | Output Sink ──
        Item {
            width: parent.width
            height: Theme.px(34)

            // Favorite Star (left)
            Rectangle {
                anchors.left: parent.left
                anchors.leftMargin: Theme.px(6)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.px(32); height: width; radius: width / 2
                color: starMa.containsMouse ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                scale: starMa.pressed ? 0.88 : 1.0
                Behavior on scale { Spring { epsilon: 0.01 } }

                Icon {
                    anchors.centerIn: parent
                    name: "star"
                    size: Theme.px(20)
                    color: root.starred ? Media.trackAccent : Qt.rgba(1, 1, 1, 0.42)
                }
                MouseArea {
                    id: starMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.starred = !root.starred
                }
            }

            // Center transport controls: fast_rewind | pause/play | fast_forward
            Row {
                anchors.centerIn: parent
                spacing: Theme.px(22)

                Rectangle {
                    readonly property bool canUse: root.player !== null && root.player.canGoPrevious
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(34); height: width; radius: width / 2
                    color: (canUse && prevMa.containsMouse) ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                    opacity: canUse ? 1.0 : 0.35
                    scale: (canUse && prevMa.pressed) ? 0.86 : 1.0
                    Behavior on scale { Spring { epsilon: 0.01 } }

                    Icon {
                        anchors.centerIn: parent
                        name: "fast_rewind"
                        size: Theme.px(24)
                        color: "#FFFFFF"
                    }
                    MouseArea {
                        id: prevMa
                        anchors.fill: parent
                        enabled: parent.canUse
                        hoverEnabled: true
                        cursorShape: parent.canUse ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: Media.prev()
                    }
                }

                Rectangle {
                    readonly property bool canUse: root.player !== null
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(38); height: width; radius: width / 2
                    color: (canUse && playMa.containsMouse) ? Qt.rgba(1, 1, 1, 0.10) : "transparent"
                    opacity: canUse ? 1.0 : 0.35
                    scale: (canUse && playMa.pressed) ? 0.86 : 1.0
                    Behavior on scale { Spring { epsilon: 0.01 } }

                    Icon {
                        anchors.centerIn: parent
                        name: Media.playing ? "pause" : "play_arrow"
                        size: Theme.px(28)
                        color: "#FFFFFF"
                    }
                    MouseArea {
                        id: playMa
                        anchors.fill: parent
                        enabled: parent.canUse
                        hoverEnabled: true
                        cursorShape: parent.canUse ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: Media.togglePlay()
                    }
                }

                Rectangle {
                    readonly property bool canUse: root.player !== null && root.player.canGoNext
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.px(34); height: width; radius: width / 2
                    color: (canUse && nextMa.containsMouse) ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                    opacity: canUse ? 1.0 : 0.35
                    scale: (canUse && nextMa.pressed) ? 0.86 : 1.0
                    Behavior on scale { Spring { epsilon: 0.01 } }

                    Icon {
                        anchors.centerIn: parent
                        name: "fast_forward"
                        size: Theme.px(24)
                        color: "#FFFFFF"
                    }
                    MouseArea {
                        id: nextMa
                        anchors.fill: parent
                        enabled: parent.canUse
                        hoverEnabled: true
                        cursorShape: parent.canUse ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: Media.next()
                    }
                }
            }

            // Audio Output Sink Selector (right of fast_forward)
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: Theme.px(6)
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.px(32); height: width; radius: width / 2
                color: root.sinkMenuOpen ? Qt.rgba(1, 1, 1, 0.16) : (sinkBtnMa.containsMouse ? Qt.rgba(1, 1, 1, 0.08) : "transparent")
                scale: sinkBtnMa.pressed ? 0.88 : 1.0
                Behavior on scale { Spring { epsilon: 0.01 } }

                Icon {
                    anchors.centerIn: parent
                    name: "podcasts"
                    size: Theme.px(20)
                    color: root.sinkMenuOpen ? "#FFFFFF" : Qt.rgba(1, 1, 1, 0.55)
                }
                MouseArea {
                    id: sinkBtnMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.sinkMenuOpen = !root.sinkMenuOpen
                }
            }
        }

        // ── 4. Expandable Audio Output Sink Selector ──
        Column {
            visible: root.sinkMenuOpen
            width: parent.width
            spacing: Theme.px(4)

            Rectangle {
                width: parent.width
                height: 1
                color: Qt.rgba(1, 1, 1, 0.10)
            }

            Text {
                text: "Audio Output"
                color: Qt.rgba(1, 1, 1, 0.45)
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(10)
                font.weight: Font.Medium
                topPadding: Theme.px(2)
            }

            Repeater {
                model: root.sinks
                Rectangle {
                    id: sinkRow
                    required property var modelData
                    readonly property bool current: root.isDefaultSink(modelData)
                    width: parent.width
                    height: Theme.px(30)
                    radius: Theme.px(8)
                    color: current ? Qt.rgba(1, 1, 1, 0.14) : (srMa.containsMouse ? Qt.rgba(1, 1, 1, 0.07) : "transparent")

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.px(8)
                        anchors.right: sinkCheck.left
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.px(8)

                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: root.sinkIcon(sinkRow.modelData)
                            size: Theme.px(14)
                            color: sinkRow.current ? "#FFFFFF" : Qt.rgba(1, 1, 1, 0.55)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.cleanSinkName(sinkRow.modelData)
                            color: sinkRow.current ? "#FFFFFF" : Qt.rgba(1, 1, 1, 0.72)
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.px(11)
                            font.weight: sinkRow.current ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                            width: parent.width - Theme.px(22)
                        }
                    }

                    Icon {
                        id: sinkCheck
                        visible: sinkRow.current
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.px(8)
                        anchors.verticalCenter: parent.verticalCenter
                        name: "check"
                        size: Theme.px(14)
                        color: "#FFFFFF"
                    }

                    MouseArea {
                        id: srMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Audio.setSink(sinkRow.modelData);
                            root.sinkMenuOpen = false;
                        }
                    }
                }
            }
        }
    }
}
