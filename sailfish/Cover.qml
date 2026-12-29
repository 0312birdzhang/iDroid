// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

CoverBackground {
    id: cover
    clip: true

    // Keep the launcher silhouette monochrome so it follows the ambience.
    Item {
        anchors.centerIn: parent
        width: Math.min(cover.width, cover.height * 0.68)
        height: width * 1.55
        Repeater {
            model: [
                { x: -0.54, y: -0.30, scale: 0.48, angle: -28 },
                { x:  0.32, y: -0.58, scale: 0.68, angle: 27 },
                { x: -0.32, y:  0.58, scale: 0.68, angle: 207 },
                { x:  0.54, y:  0.30, scale: 0.48, angle: 152 },
                { x: 0, y: 0, scale: 1, angle: 0 }
            ]
            delegate: Rectangle {
                id: device
                readonly property bool central: modelData.angle === 0
                readonly property color ink: cover.palette.primaryColor
                anchors.centerIn: parent
                anchors.horizontalCenterOffset: parent.width * modelData.x
                anchors.verticalCenterOffset: parent.height * modelData.y
                width: parent.width * 0.56 * modelData.scale
                height: width * 1.74
                rotation: modelData.angle
                opacity: central ? 1 : 0.33
                color: "transparent"
                radius: width * 0.19
                border.width: Math.max(1, width * 0.048)
                border.color: ink
                antialiasing: true
                Label {
                    visible: device.central
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: -parent.height * 0.17
                    color: device.ink
                    text: "iFish"
                    font.pixelSize: parent.width * 0.33
                }
                Item {
                    width: parent.width * 0.76
                    height: width * 0.87
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: parent.width * 0.22
                    clip: true
                    Repeater {
                        model: 2
                        Rectangle {
                            width: parent.width * 1.42
                            height: width
                            rotation: 45
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: parent.height * (0.35 + index * 0.29)
                            color: device.ink
                            opacity: index ? 0.82 : 0.38
                            antialiasing: true
                        }
                    }
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: parent.width * 0.105
                    width: parent.width * 0.29
                    height: parent.width * 0.042
                    radius: height / 2
                    color: device.ink
                }
            }
        }
    }
}
