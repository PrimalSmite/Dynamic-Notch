import Quickshell
import Quickshell.Wayland
import QtQuick
import qs.services

// Wayland ext-session-lock-v1 lockscreen host.
// Instantiates zero surfaces when unlocked (0% idle CPU/GPU).
WlSessionLock {
    id: sessionLock
    locked: Lock.locked

    onLockStateChanged: {
        if (!sessionLock.locked && (Lock.locked || Lock.unlocking)) {
            Lock.finishUnlock();
        }
    }

    surface: Component {
        WlSessionLockSurface {
            id: lockSurface
            color: "transparent"

            LockSurfaceContent {
                anchors.fill: parent
                screen: lockSurface.screen
            }
        }
    }
}
