pragma Singleton
import Quickshell
import Quickshell.Services.UPower
import QtQuick

// CPU power profile controller backed by power-profiles-daemon via UPower (0% idle CPU).
Singleton {
    id: root

    readonly property bool available: true
    readonly property bool hasPerformance: PowerProfiles.hasPerformanceProfile

    readonly property string profileKey: keyForProfile(PowerProfiles.profile)
    readonly property string profileLabel: labelForKey(profileKey)
    readonly property string profileIcon: iconForKey(profileKey)
    readonly property int profileTier: tierForKey(profileKey)
    readonly property color profileColor: colorForKey(profileKey)

    property bool _initialized: false

    signal profileSwitched(string key, string label, string icon, int tier)

    function keyForProfile(p) {
        if (p === PowerProfile.PowerSaver) return "power-saver";
        if (p === PowerProfile.Performance) return "performance";
        return "balanced";
    }

    function labelForKey(key) {
        if (key === "power-saver") return "Power Saver";
        if (key === "performance") return "Performance";
        return "Balanced";
    }

    function iconForKey(key) {
        if (key === "power-saver") return "eco";
        if (key === "performance") return "bolt";
        return "balance";
    }

    function tierForKey(key) {
        if (key === "power-saver") return 0;
        if (key === "performance") return 2;
        return 1;
    }

    function colorForKey(key) {
        if (key === "power-saver") return Theme.mint;
        if (key === "performance") return Theme.orange;
        return Theme.blue;
    }

    function setProfile(key) {
        const k = String(key || "").toLowerCase();
        if (k === "power-saver" || k === "saver") {
            PowerProfiles.profile = PowerProfile.PowerSaver;
        } else if (k === "performance" || k === "perf") {
            if (PowerProfiles.hasPerformanceProfile) {
                PowerProfiles.profile = PowerProfile.Performance;
            }
        } else if (k === "balanced") {
            PowerProfiles.profile = PowerProfile.Balanced;
        }
    }

    function cycleProfile(delta) {
        const order = PowerProfiles.hasPerformanceProfile
            ? ["power-saver", "balanced", "performance"]
            : ["power-saver", "balanced"];
        const cur = order.indexOf(root.profileKey);
        const step = (delta === undefined || delta >= 0) ? 1 : -1;
        const next = (cur + step + order.length) % order.length;
        setProfile(order[next]);
    }

    Connections {
        target: PowerProfiles
        function onProfileChanged() {
            if (!root._initialized) return;
            const k = root.keyForProfile(PowerProfiles.profile);
            root.profileSwitched(k, root.labelForKey(k), root.iconForKey(k), root.tierForKey(k));
        }
    }

    Component.onCompleted: {
        Qt.callLater(function() { root._initialized = true; });
    }
}
