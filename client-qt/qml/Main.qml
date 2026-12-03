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

    background: Image {
        source: "background.png"
        fillMode: Image.PreserveAspectCrop
    }

    // The catalog is refreshed every few seconds, so selectedProfile gets a new
    // JS object even when the name did not change. Track the name actually
    // playing to avoid treating a state refresh as a profile switch.
    property string activeProfileName: ""

    function startStream() {
        if (!settings.play || !settings.selectedProfile) {
            return;
        }
        root.activeProfileName = settings.selectedProfile.name;
        backend.play(settings.selectedProfile.name);
        camera.play = true;
    }

    function stopStream() {
        camera.play = false;
        backend.stop();
    }

    function switchStream() {
        // Same effect as changing quality on YouTube: tear down the current
        // RTSP session, then start the newly selected profile's mount.
        if (!settings.selectedProfile) {
            return;
        }
        root.activeProfileName = settings.selectedProfile.name;
        camera.play = false;
        // Let the old TEARDOWN and the source rebind settle before reconnecting.
        Qt.callLater(function() { root.startStream(); });
    }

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
                if (!settings.play || !settings.selectedProfile) {
                    return;
                }
                // The catalog refresh creates a new selectedProfile object even
                // when the name is unchanged; only a real name change switches.
                if (settings.selectedProfile.name === root.activeProfileName) {
                    return;
                }
                root.switchStream();
            }
            onPlayChanged: {
                if (settings.play == true) {
                    root.startStream();
                } else {
                    root.stopStream();
                }
            }
            profiles: backend.profiles
            Layout.fillWidth: true
        }
        ErrorBanner {
            Layout.fillWidth: true
            lastError: backend.lastError
            profileError: settings.selectedProfile ? settings.selectedProfile.lastError : ""
        }
    }

    CameraBackend {
        id: backend
    }
}
