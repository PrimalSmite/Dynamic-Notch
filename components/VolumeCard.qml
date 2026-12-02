import QtQuick
import Quickshell.Services.Pipewire
import qs.services

// Compact volume card in Dynamic Notch / iOS style:
// mute button, output name, sleek slider, and horizontal output pills.
Rectangle {
    id: root

    readonly property var _rawSinks: Pipewire.nodes ? Pipewire.nodes.values.filter(n => n && n.isSink && !n.isStream) : []
    readonly property var sinks: _rawSinks.filter(n => n.audio)

    function cleanSinkName(n) {
        if (!n) return "";
        let s = n.description || n.nickname || n.name || "";
        s = s.replace(/Analog Stereo/gi, "Speakers")
             .replace(/Digital Stereo \(HDMI.*?\)/gi, "HDMI")
             .replace(/Audio Controller/gi, "");
        return s.trim() || "Audio Output";
    }

    // Russian words below are PipeWire device descriptions used for icon detection, not UI copy.
    function sinkIcon(n) {
        if (!n) return "volume_up";
        const name = ((n.description || "") + " " + (n.name || "")).toLowerCase();
        if (name.includes("headphone") || name.includes("headset") || name.includes("наушник")) return "headphones";
        if (name.includes("hdmi") || name.includes("displayport") || name.includes("tv")) return "tv";
        if (name.includes("speaker") || name.includes("динамик")) return "speaker";
        return "volume_up";
    }

    implicitHeight: col.implicitHeight + 2 * Theme.px(12)
    radius: Theme.px(18)
    color: Theme.card

    PwObjectTracker { objects: root._rawSinks }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        onWheel: w => Audio.step(w.angleDelta.y > 0 ? 0.03 : -0.03)
    }

    Column {
        id: col
        width: parent.width - 2 * Theme.px(12)
        x: Theme.px(12)
        y: Theme.px(12)
        spacing: Theme.px(10)

        // Header: Mute, output name, and percentage
        Item {
            width: parent.width
            height: Theme.px(34)

            Rectangle {
                id: muteBtn
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.px(32)
                height: Theme.px(32)
                radius: Theme.px(10)
                color: Audio.muted ? Theme.alert : Qt.rgba(1, 1, 1, 0.10)
                scale: muteMa.pressed ? 0.90 : (muteMa.containsMouse ? 1.04 : 1.0)
                Behavior on color { ColorAnimation { duration: 160 } }
                Behavior on scale { Spring { epsilon: 0.01 } }

                Icon {
                    anchors.centerIn: parent
                    name: Audio.icon
                    size: Theme.px(17)
                    color: Audio.muted ? Theme.text : Theme.controlFill
                }
                MouseArea {
                    id: muteMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: Audio.toggleMute()
                }
            }

            Column {
                anchors.left: muteBtn.right
                anchors.leftMargin: Theme.px(10)
                anchors.right: pct.left
                anchors.rightMargin: Theme.px(10)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.px(1)

                Text {
                    text: "Volume"
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(13)
                    font.weight: Font.DemiBold
                }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: Audio.muted ? "Muted [M]" : root.cleanSinkName(Audio.sink)
                    color: Audio.muted ? Theme.alert : Theme.text2
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(11)
                }
            }

            Text {
                id: pct
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: Math.round(Audio.volume * 100) + "%"
                color: Audio.muted ? Theme.alert : Theme.controlFill
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(17)
                font.weight: Font.Bold
                font.features: { "tnum": 1 }
            }
        }

        // Interactive slider
        Bar {
            width: parent.width
            height: Theme.px(12)
            value: Audio.muted ? 0 : Audio.volume
            tint: Audio.muted ? Theme.alert : Theme.controlFill
            interactive: true
            onMoved: v => Audio.setVolume(v)
        }

        // Audio outputs (horizontal scrollable row of pills if more than one)
        Flickable {
            id: sinkScroll
            width: parent.width
            height: Theme.px(24)
            visible: root.sinks.length > 1
            clip: true
            contentWidth: sinkRow.implicitWidth
            boundsBehavior: Flickable.StopAtBounds

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.NoButton
                onWheel: w => {
                    if (sinkScroll.contentWidth > sinkScroll.width) {
                        const maxX = sinkScroll.contentWidth - sinkScroll.width;
                        sinkScroll.contentX = Math.max(0, Math.min(maxX, sinkScroll.contentX - w.angleDelta.y * 0.5));
                        w.accepted = true;
                    } else {
                        w.accepted = false;
                    }
                }
            }

            Row {
                id: sinkRow
                spacing: Theme.px(6)

                Repeater {
                    model: root.sinks
                    Rectangle {
                        id: chip
                        required property var modelData
                        readonly property bool current: modelData === Audio.sink
                        height: Theme.px(24)
                        width: chipRow.implicitWidth + Theme.px(16)
                        radius: height / 2
                        color: current ? Theme.text : Qt.rgba(1, 1, 1, 0.08)
                        scale: chipMa.pressed ? 0.92 : 1.0
                        Behavior on color { ColorAnimation { duration: 160 } }
                        Behavior on scale { Spring { epsilon: 0.01 } }

                        Row {
                            id: chipRow
                            anchors.centerIn: parent
                            spacing: Theme.px(5)

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: root.sinkIcon(chip.modelData)
                                size: Theme.px(13)
                                color: chip.current ? Theme.textOnLight : Theme.text2
                            }

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.cleanSinkName(chip.modelData)
                                color: chip.current ? Theme.textOnLight : Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.px(11)
                                font.weight: Font.Medium
                            }
                        }

                        MouseArea {
                            id: chipMa
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Audio.setSink(chip.modelData)
                        }
                    }
                }
            }
        }
    }
}
