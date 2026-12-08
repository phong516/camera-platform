import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    color: "transparent"
    border.color: "lightgray"
    implicitHeight: content.implicitHeight
    property var profiles: []
    property var profileNames: []
    property string selectedProfileName: ""
    readonly property var selectedProfile: profiles.find(profile => profile.name === profilesList.currentText)
    property bool play: false

    onProfilesChanged: {
        const names = root.profiles.map(profile => profile.name);
        if (names.length !== root.profileNames.length ||
                names.some((name, index) => name !== root.profileNames[index])) {
            root.profileNames = names;
        }
    }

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
                model: root.profileNames
                onActivated: index => {
                    root.selectedProfileName = textAt(index);
                }
                onModelChanged: {
                    const idx = root.profileNames.indexOf(root.selectedProfileName);
                    currentIndex = idx >= 0 ? idx : (root.profileNames.length > 0 ? 0 : -1);
                    root.selectedProfileName = currentIndex >= 0 ? root.profileNames[currentIndex] : "";
                }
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
