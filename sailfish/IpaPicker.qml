// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.6
import Sailfish.Pickers 1.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: pickerWindow

    property bool choosing: false
    function beginSelection() {
        if (!ipaInstaller.busy) openPicker.start()
    }
    Timer {
        id: openPicker
        interval: 50
        onTriggered: {
            if (pageStack.busy || !pageStack.currentPage) restart()
            else if (pageStack.depth === 1) pickerWindow.choose()
        }
    }
    function choose() {
        choosing = true
        pageStack.push(filePicker, {}, PageStackAction.Immediate)
    }
    Component {
        id: filePicker
        FilePickerPage {
            title: ipaAction
            nameFilters: ["*.ipa"]
            onSelectedContentPropertiesChanged: {
                if (selectedContentProperties && selectedContentProperties.filePath) {
                    pickerWindow.choosing = false
                    ipaInstaller.installIpa(selectedContentProperties.filePath)
                }
            }
        }
    }
    initialPage: Component {
        Page {
            onStatusChanged: {
                if (status !== PageStatus.Active) return
                if (pickerWindow.choosing) {
                    pickerWindow.choosing = false
                    homeOverlay.closeIpaPicker()
                }
            }
            allowedOrientations: Orientation.All

            SilicaFlickable {
                anchors.fill: parent
                contentHeight: statusColumn.height + Theme.paddingLarge
                VerticalScrollDecorator {}

                Column {
                    id: statusColumn
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    spacing: Theme.paddingLarge

                    PageHeader { title: ipaAction }
                    Label {
                        width: parent.width
                        text: ipaInstaller.status
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.primaryColor
                    }
                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        enabled: !ipaInstaller.busy
                        text: selectAction
                        onClicked: pickerWindow.choose()
                    }
                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: returnAction
                        onClicked: homeOverlay.closeIpaPicker()
                    }
                }
            }
        }
    }
}
