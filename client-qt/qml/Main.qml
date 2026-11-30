import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    title: "Camera Platform"
    visible: true
    visibility: Window.Maximized
    flags: Qt.Window | Qt.WindowTitleHint | Qt.WindowSystemMenuHint | Qt.WindowCloseButtonHint | Qt.WindowMinimizeButtonHint
    ColumnLayout {
        id: columnLayout
        anchors.fill: parent
        StatusBar {
            statusText: backend.statusText
            resolution: backend.resolution
            fps: backend.fps
            streaming: backend.streaming
            bitrateKbps: backend.bitrateKbps
            cpuPercent: backend.cpuPercent
            lastError: backend.lastError
            Layout.fillWidth: true
        }
        CameraView {
            id: camera
            profile: settings.selectedProfile
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        Settings {
            id: settings
            onSelectedProfileChanged: {
                if (!settings.selectedProfile || settings.play == false) {
                    return;
                }
            }
            onPlayChanged: {
                if (!settings.selectedProfile) {
                    return;
                }
                if (settings.play == true) {
                    backend.play(settings.selectedProfile.name);
                    camera.play = true;
                } else {
                    camera.play = false;
                    backend.stop();
                }
            }
            profiles: backend.profiles
            Layout.fillWidth: true
        }
    }

    CameraBackend {
        id: backend
    }
}
