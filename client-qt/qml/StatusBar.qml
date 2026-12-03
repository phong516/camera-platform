import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    implicitHeight: layout.implicitHeight * 1.25
    color: "transparent"

    property string statusText: "off"
    property string resolution: "0x0"
    property int fps: 0
    property bool streaming: false
    property double bitrateKbps: 0.0
    property double cpuPercent: 0.0
    property string lastError: ""

    RowLayout {
        id: layout
        anchors.fill: parent
        spacing: 10
        Rectangle {
            implicitWidth: 10
            implicitHeight: 10
            radius: 5
            color: root.streaming ? "green" : "red"
            Layout.alignment: Qt.AlignVCenter;
        }
        Label {
            id: action
            text: root.streaming ? root.statusText : "off"
            color: "white"
        }
        Label {
            id: resolution
            text: root.streaming ? root.resolution : "0x0"
            color: "white"
        }
        Label {
            id: fps
            text: (root.streaming ? root.fps : 0) + " fps"
            color: "white"
        }
        Label {
            id: bitrate
            text: (root.streaming ? root.bitrateKbps : 0) + " Kbps"
            color: "white"
        }
        Label {
            id: latency
            text: "0 ms"
            color: "white"
        }
        Item {
            Layout.fillWidth: true
        }
        // Button {
        //     id: setting
        //     text: "Settings"
        //     Layout.rightMargin: 5
        // }
    }
}
