// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

Page {
    id: page
    allowedOrientations: Orientation.All

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: content.height + Theme.paddingLarge
        VerticalScrollDecorator {}

        Column {
            id: content
            width: parent.width
            spacing: Theme.paddingLarge
            PageHeader { title: qsTr("About") }

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.paddingLarge
                Image {
                    width: Theme.iconSizeLauncher
                    height: width
                    source: "harbour-guest-panel.png"
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    Label { text: "iFish"; font.pixelSize: Theme.fontSizeExtraLarge }
                    Label {
                        text: qsTr("Version %1").arg(Qt.application.version)
                        color: Theme.secondaryColor
                        font.pixelSize: Theme.fontSizeSmall
                    }
                }
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                text: qsTr("iFish brings iDroid to Sailfish OS. It runs iOS apps and system services directly on compatible ARM64 devices. You can also try iPadOS and watchOS.")
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.secondaryColor
                text: qsTr("Choose a system on the start page, then download its firmware from Apple or import an IPSW file. Each system keeps its own data. Firmware is distributed separately.")
            }
            SectionHeader { text: qsTr("Project links") }
            Repeater {
                model: [
                    { name: qsTr("iFish source code"), url: "https://github.com/0312birdzhang/iDroid" },
                    { name: qsTr("Upstream project · iDroid"), url: "https://github.com/tiann/iDroid" },
                    { name: qsTr("License · GPL version 3 or later"), url: "https://github.com/0312birdzhang/iDroid/blob/main/LICENSE" }
                ]
                BackgroundItem {
                    width: content.width
                    height: Math.max(Theme.itemSizeSmall, link.implicitHeight + 2 * Theme.paddingMedium)
                    onClicked: Qt.openUrlExternally(modelData.url)
                    Label {
                        id: link
                        anchors.verticalCenter: parent.verticalCenter
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        wrapMode: Text.Wrap
                        color: parent.highlighted ? Theme.primaryColor : Theme.highlightColor
                        text: modelData.name
                    }
                }
            }
        }
    }
}
