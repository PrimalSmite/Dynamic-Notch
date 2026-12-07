//@ pragma UseQApplication
import Quickshell
import Quickshell.Wayland
import QtQuick
import qs.services

// Dynamic Notch for Hyprland.
// Run: qs -p /path/to/this/folder (or copy to ~/.config/quickshell)
ShellRoot {
    Variants {
        model: (Wallpapers.active && Wallpapers.currentWall !== "" && !Wallpapers.externalDaemonActive) ? Quickshell.screens : []
        PanelWindow {
            id: bgWin
            required property ShellScreen modelData
            screen: modelData
            visible: true
            color: Theme.bg

            anchors {
                top: true
                bottom: true
                left: true
                right: true
            }
            exclusionMode: ExclusionMode.Ignore
            WlrLayershell.layer: WlrLayer.Background
            WlrLayershell.namespace: "dynamic-notch-wallpaper"
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.None
            mask: Region {}

            readonly property string targetSource: Wallpapers.fileUrl(Wallpapers.currentWall)
            readonly property size physSize: modelData
                ? Qt.size(Math.round(modelData.width * (modelData.devicePixelRatio || 1)),
                          Math.round(modelData.height * (modelData.devicePixelRatio || 1)))
                : Qt.size(0, 0)

            onTargetSourceChanged: {
                if (!targetSource) return;
                if (fadeAnim.running && frontImg.opacity > 0.4 && frontImg.source !== "") {
                    backImg.source = frontImg.source;
                }
                fadeAnim.stop();
                frontImg.opacity = 0;
                frontImg.scale = 1.03;
                frontImg.source = targetSource;
                if (frontImg.status === Image.Ready)
                    fadeAnim.restart();
            }

            Component.onCompleted: {
                if (targetSource) {
                    backImg.source = targetSource;
                    frontImg.source = "";
                    frontImg.opacity = 0;
                }
            }

            Image {
                id: backImg
                anchors.fill: parent
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: physSize.width > 0 ? physSize : undefined
            }

            Image {
                id: frontImg
                anchors.fill: parent
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: physSize.width > 0 ? physSize : undefined
                opacity: 0
                scale: 1.03

                onStatusChanged: {
                    if (status === Image.Ready && opacity < 1 && !fadeAnim.running)
                        fadeAnim.restart();
                }

                ParallelAnimation {
                    id: fadeAnim
                    NumberAnimation {
                        target: frontImg
                        property: "opacity"
                        from: 0
                        to: 1
                        duration: 420
                        easing.type: Easing.OutCubic
                    }
                    NumberAnimation {
                        target: frontImg
                        property: "scale"
                        from: 1.03
                        to: 1.0
                        duration: 480
                        easing.type: Easing.OutCubic
                    }
                    onFinished: {
                        const s = frontImg.source;
                        backImg.source = s;
                        frontImg.source = "";
                        frontImg.opacity = 0;
                    }
                }
            }
        }
    }

    Variants {
        model: Quickshell.screens
        Island {}
    }

    LazyLoader {
        active: HyprConf.windowOpen
        SettingsWindow {}
    }

    LockScreen {}

    Component.onCompleted: {
        void Clipboard.count;
    }
}
