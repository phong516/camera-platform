import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// Bottom strip for user-visible failures (see UI-PROTOTYPE.md):
/// - lastError: client/transport failure from CameraBackend.lastError
/// - profileError: ProfileInfo.lastError of the selected profile, non-empty
///   only while that profile is in state "error"
/// Hidden while both are empty; one line per non-empty source.
Rectangle {
    id: root
    property string lastError: ""
    property string profileError: ""

    readonly property bool hasError: lastError !== "" || profileError !== ""
    visible: hasError
    implicitHeight: content.implicitHeight + 10
    color: "#ffd9d9"

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 5
        spacing: 2
        Label {
            text: "⚠ " + root.lastError
            visible: root.lastError !== ""
            color: "#b00020"
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Label {
            text: "⚠ " + root.profileError
            visible: root.profileError !== ""
            color: "#b00020"
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
    }
}
