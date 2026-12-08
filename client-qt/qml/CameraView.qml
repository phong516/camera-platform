import QtQuick
import QtMultimedia
import QtQuick.Controls

Item {
    id: root
    property var profile: null
    property bool play: false
    property bool isLoading: false
    readonly property string source: (root.profile && root.profile.url) ? root.profile.url : ""
    MediaPlayer {
        id: player
        videoOutput: output
        onErrorOccurred: (error, errorString) => {
            console.error(errorString);
            root.isLoading = false;
        }
    }

    VideoOutput {
        id: output
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectFit
        endOfStreamPolicy: VideoOutput.KeepLastFrame
    }

    Connections {
        target: output.videoSink
        function onVideoFrameChanged(frame) {
            root.isLoading = false;
        }
    }

    BusyIndicator {
        anchors.centerIn: output
        running: root.isLoading
        visible: root.isLoading
    }

    onPlayChanged: {
        if (play) {
            if (!root.source)
                return;
            isLoading = true;
            player.source = root.source
            player.play();
        } else {
            player.stop();
            player.source = "";
            isLoading = false;
        }
    }
}
