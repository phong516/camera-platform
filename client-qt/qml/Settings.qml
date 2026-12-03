import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    color: "transparent"
    border.color: "lightgray"
    implicitHeight: content.implicitHeight
    property var profiles: []
    property string resolution: ""
    property int fps: 0
    readonly property var selectedProfile: profiles.find(profile => profile.name == profilesList.currentText)
    property bool play: false
    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 10
        GridLayout {
            columns: 2
            columnSpacing: 5
            rowSpacing: 5
            Label {
                text: "Source"
                color: "white"
            }
            ComboBox {
                id: profilesList
                model: root.profiles.map(profile => profile.name)
                currentIndex: 0
            }
            Label {
                text: "Resolution"
                color: "white"
            }
            Label {
                text: root.selectedProfile ? root.selectedProfile.width + "x" + root.selectedProfile.height : ""
                color: "white"
            }
            Label {
                text: "FPS"
                color: "white"
            }
            Label {
                text: root.selectedProfile ? root.selectedProfile.fps : ""
                color: "white"
            }
        }
        RowLayout {
            Button {
                text: root.play ? "Stop" : "Start"
                onClicked: {
                    root.play = !root.play;
                }
            }
        }
    }
}
