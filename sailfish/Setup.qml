// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.6
import Nemo.KeepAlive 1.2
import Sailfish.Pickers 1.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: window
    cover: Qt.resolvedUrl("Cover.qml")
    property int refreshIndex: refreshDefault
    property bool lowerResolution: lowerDefault
    property int widthIndex: widthDefault
    property int islandIndex: islandDefault
    property bool immersive: immersiveDefault
    property bool mobileSignal: mobileDefault
    property bool lockGuest: lockDefault
    property bool backgroundAudio: backgroundDefault
    property bool syncClocks: clockDefault
    property bool syncAlarms: alarmDefault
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

                PullDownMenu {
                    MenuItem {
                        text: qsTr("About")
                        onClicked: pageStack.push(Qt.resolvedUrl("AboutPage.qml"))
                    }
                }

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

                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: firmwareSetup.hasPackageRecords
                        text: qsTr("Package records")
                        onClicked: pageStack.push(Qt.resolvedUrl("PackageRecords.qml"), {records: firmwareSetup.packageRecords()})
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("Wireless CarPlay (experimental)")
                        description: qsTr("For this boot, use Bluetooth and the current Wi-Fi network. First use updates the iOS display cache and keeps a backup.")
                        checked: window.carPlayEnabled
                        automaticCheck: false
                        onClicked: window.carPlayEnabled = !window.carPlayEnabled
                    }

                    ComboBox {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        label: qsTr("Refresh rate")
                        currentIndex: window.refreshIndex
                        menu: ContextMenu {
                            MenuItem { text: qsTr("Automatic"); onClicked: window.refreshIndex = 0 }
                            MenuItem { text: "60 Hz"; onClicked: window.refreshIndex = 1 }
                            MenuItem { text: "30 Hz"; onClicked: window.refreshIndex = 2 }
                        }
                    }

                    ComboBox {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        label: qsTr("Interface size")
                        currentIndex: window.widthIndex
                        menu: ContextMenu {
                            MenuItem { text: "iPhone 14 · 390 × 844 pt"; onClicked: window.widthIndex = 0 }
                            MenuItem { text: qsTr("Automatic"); onClicked: window.widthIndex = 1 }
                            Repeater {
                                model: [320, 346, 360, 390, 406, 460, 520]
                                MenuItem { text: modelData + " pt"; onClicked: window.widthIndex = index + 2 }
                            }
                        }
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported && window.widthIndex !== 0
                        enabled: !firmwareSetup.busy
                        text: qsTr("Immersive")
                        description: qsTr("Extend the layout on screens taller than 21:9, up to 22.5:9.")
                        checked: window.immersive
                        automaticCheck: false
                        onClicked: window.immersive = !window.immersive
                    }

                    ComboBox {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        label: qsTr("Dynamic Island")
                        currentIndex: window.islandIndex
                        menu: ContextMenu {
                            MenuItem { text: qsTr("Off"); onClicked: window.islandIndex = 0 }
                            MenuItem { text: qsTr("Live Activities"); onClicked: window.islandIndex = 1 }
                            MenuItem { text: qsTr("Always"); onClicked: window.islandIndex = 2 }
                        }
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("Lower rendering resolution")
                        description: qsTr("Render at 2× instead of 3× to reduce GPU load.")
                        checked: window.lowerResolution
                        automaticCheck: false
                        onClicked: window.lowerResolution = !window.lowerResolution
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("SDL2 display (experimental)")
                        description: qsTr("Use OpenGL ES for fullscreen display. Falls back to Qt on startup failure.")
                        checked: window.sdlDisplay
                        automaticCheck: false
                        onClicked: window.sdlDisplay = !window.sdlDisplay
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("Mobile signal")
                        description: qsTr("Show Sailfish carrier, network type and signal strength in iOS. Display only.")
                        checked: window.mobileSignal
                        automaticCheck: false
                        onClicked: window.mobileSignal = !window.mobileSignal
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("iOS Lock Screen")
                        description: qsTr("Show the iOS Lock Screen after leaving iFish or turning off the display. Only Sailfish checks your passcode.")
                        checked: window.lockGuest
                        automaticCheck: false
                        onClicked: window.lockGuest = !window.lockGuest
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice !== 2 && firmwareSetup.hostSupported
                        enabled: !firmwareSetup.busy
                        text: qsTr("Play in the background")
                        description: qsTr("Continue playing iOS audio in the background and use Sailfish media controls.")
                        checked: window.backgroundAudio
                        automaticCheck: false
                        onClicked: window.backgroundAudio = !window.backgroundAudio
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported && watchInstalled
                        enabled: !firmwareSetup.busy
                        text: qsTr("Sync stopwatch and timer")
                        description: qsTr("Open Watch from the floating menu. Open both clock apps before starting a timer.")
                        checked: window.syncClocks
                        automaticCheck: false
                        onClicked: window.syncClocks = !window.syncClocks
                    }

                    TextSwitch {
                        visible: firmwareSetup.selectedDevice === 0 && firmwareSetup.hostSupported && watchInstalled
                        enabled: !firmwareSetup.busy
                        text: qsTr("Sync new one-time alarms")
                        description: qsTr("Open Clock on iPhone and Alarms on the companion watch first. Editing, deleting or stopping a paired alarm can affect both devices.")
                        checked: window.syncAlarms
                        automaticCheck: false
                        onClicked: window.syncAlarms = !window.syncAlarms
                    }
                }
            }
        }
    }
}
