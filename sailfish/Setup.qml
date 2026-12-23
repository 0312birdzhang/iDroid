// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.6
import Nemo.KeepAlive 1.2
import Sailfish.Pickers 1.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: window
    property bool fastDisplay: fastDefault
    property bool lowerResolution: lowerDefault
    property bool sdlDisplay: sdlDefault
    property bool carPlayEnabled: carPlayDefault
    visible: true

    DisplayBlanking {
        preventBlanking: window.visible && firmwareSetup.downloading
    }

    Component {
        id: archivePicker

        FilePickerPage {
            title: firmwareSetup.importAction
            nameFilters: ["*.ipsw"]
            onSelectedContentPropertiesChanged: {
                if (selectedContentProperties && selectedContentProperties.filePath)
                    firmwareSetup.importArchive(selectedContentProperties.filePath)
            }
        }
    }

    initialPage: Component {
        Page {
            allowedOrientations: Orientation.All

            SilicaFlickable {
                anchors.fill: parent
                contentHeight: column.height + Theme.paddingLarge
                VerticalScrollDecorator {}

                Column {
                    id: column
                    width: parent.width
                    spacing: Theme.paddingLarge

                    PageHeader {
                        title: firmwareSetup.title
                    }

                    ComboBox {
                        label: qsTr("System")
                        enabled: !firmwareSetup.busy && firmwareSetup.canSelectDevice
                        currentIndex: firmwareSetup.selectedDevice
                        menu: ContextMenu {
                            MenuItem { text: "iPhone 14 — iOS"; onClicked: firmwareSetup.selectedDevice = 0 }
                            MenuItem { text: "iPad mini 6 — iPadOS"; onClicked: firmwareSetup.selectedDevice = 1 }
                            MenuItem { text: "Apple Watch Series 9 — watchOS"; onClicked: firmwareSetup.selectedDevice = 2 }
                        }
                    }

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        visible: firmwareSetup.hostSupported
                        text: firmwareSetup.description
                        wrapMode: Text.WordWrap
                        color: Theme.secondaryColor
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: carPlayTitle
                        description: carPlayHint
                        checked: window.carPlayEnabled
                        automaticCheck: false
                        onClicked: window.carPlayEnabled = !window.carPlayEnabled
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: fastTitle
                        description: fastHint
                        checked: window.fastDisplay
                        automaticCheck: false
                        onClicked: window.fastDisplay = !window.fastDisplay
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: lowerTitle
                        description: lowerHint
                        checked: window.lowerResolution
                        automaticCheck: false
                        onClicked: window.lowerResolution = !window.lowerResolution
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: sdlTitle
                        description: sdlHint
                        checked: window.sdlDisplay
                        automaticCheck: false
                        onClicked: window.sdlDisplay = !window.sdlDisplay
                    }

                    ProgressBar {
                        width: parent.width
                        visible: firmwareSetup.busy
                        label: firmwareSetup.status
                        minimumValue: 0
                        maximumValue: 1
                        value: Math.max(0, firmwareSetup.progress)
                        indeterminate: firmwareSetup.progress < 0
                    }

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        visible: !firmwareSetup.busy && text.length > 0
                        text: firmwareSetup.status
                        wrapMode: Text.Wrap
                    }

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        visible: text.length > 0
                        text: firmwareSetup.detail
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.secondaryColor
                    }

                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: firmwareSetup.action
                        visible: text.length > 0
                        enabled: firmwareSetup.actionEnabled
                        onClicked: firmwareSetup.trigger()
                    }

                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: firmwareSetup.importAction
                        visible: !firmwareSetup.busy
                        enabled: firmwareSetup.hostSupported
                        onClicked: pageStack.push(archivePicker)
                    }
                }
            }
        }
    }
}
