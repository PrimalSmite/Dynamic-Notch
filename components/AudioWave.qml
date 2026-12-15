import QtQuick
import qs.services

// 4-band audio-reactive wave for compact Live Activity media wing.
// Driven by Spectrum (cava at 12 Hz) when active & visible, with smooth fade-out when silent/paused.
Row {
    id: root

    property bool active: false
    property string mode: "media" // "media" | "call"
    property color color: Theme.text
    property real maxH: Theme.px(12)
    property real minH: Theme.px(3)

    spacing: Theme.px(1.5)
    height: maxH

    readonly property bool _consume: root.active && root.visible
    property string _registeredMode: ""

    function _unregister() {
        if (_registeredMode === "media") {
            Spectrum.activeConsumers = Math.max(0, Spectrum.activeConsumers - 1);
        } else if (_registeredMode === "call") {
            Spectrum.callConsumers = Math.max(0, Spectrum.callConsumers - 1);
        }
        _registeredMode = "";
    }

    function _syncConsumer() {
        const target = _consume ? root.mode : "";
        if (target === _registeredMode) return;
        _unregister();
        if (target === "media") {
            Spectrum.activeConsumers++;
            _registeredMode = "media";
        } else if (target === "call") {
            Spectrum.callConsumers++;
            _registeredMode = "call";
        }
    }

    on_ConsumeChanged: _syncConsumer()
    onModeChanged: _syncConsumer()
    Component.onCompleted: _syncConsumer()
    Component.onDestruction: _unregister()

    Repeater {
        model: 4

        Rectangle {
            required property int index
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.px(2)
            radius: width / 2
            color: root.color

            readonly property var _srcLevels: root.mode === "call" ? Spectrum.callLevels : Spectrum.levels
            readonly property real _lvl: (root.active && _srcLevels.length > index) ? _srcLevels[index] : 0
            readonly property real _shaped: Math.pow(Math.max(0, Math.min(1, _lvl)), 1.4)
            height: root.minH + (root.maxH - root.minH) * _shaped

            Behavior on height {
                enabled: !root.active || _lvl === 0
                Spring { epsilon: 0.03 }
            }
        }
    }
}
