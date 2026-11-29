pragma Singleton
import QtQuick
import Quickshell

// Shared SystemClock singleton so multi-monitor setups evaluate time/date once.
Singleton {
    id: root

    readonly property var date: sysClock.date
    readonly property string timeText: Qt.formatTime(sysClock.date, IslandPrefs.showSeconds ? "HH:mm:ss" : "HH:mm")
    readonly property string dateText: sysClock.date.toLocaleDateString(Qt.locale("en_US"), "ddd d MMM").replace(/\./g, "").toUpperCase()

    SystemClock {
        id: sysClock
        precision: IslandPrefs.showSeconds ? SystemClock.Seconds : SystemClock.Minutes
    }
}
