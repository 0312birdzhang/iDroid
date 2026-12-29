// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

Page {
    id: page
    property var records
    function environment(key) {
        if (key === "rootless") return "Rootless"
        if (key === "roothide") return "RootHide"
        if (key === "legacy") return qsTr("Legacy environment")
        if (key === "none") return qsTr("No record")
        return qsTr("Cannot read record")
    }
    function status(stage) {
        switch (stage) {
        case "installed": return qsTr("Registered")
        case "restored": return qsTr("Previous version restored")
        case "recovery": return qsTr("Recovery pending")
        case "failed": return qsTr("Failed")
        case "checking": return qsTr("Checking")
        case "registering": return qsTr("Registering")
        case "moving": return qsTr("Installing")
        case "restoring": return qsTr("Restoring")
        default: return qsTr("No confirmed result")
        }
    }
    allowedOrientations: Orientation.All
    SilicaListView {
        anchors.fill: parent
        model: page.records && page.records.receipts ? page.records.receipts : []
        header: Column {
            width: page.width
            PageHeader { title: qsTr("Package records") }
            DetailItem {
                label: qsTr("Environment")
                value: page.environment(page.records ? page.records.environment : "")
            }
            SectionHeader { text: qsTr("Recent IPA installations") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2*x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: page.records && page.records.receipts && page.records.receipts.length ?
                    qsTr("Up to 50 receipts. An app may have been removed since installation.") :
                    qsTr("No IPA receipts")
            }
        }
        delegate: ListItem {
            width: page.width
            contentHeight: Math.max(Theme.itemSizeMedium, info.height + Theme.paddingLarge)
            Column {
                id: info
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2*x
                Label { width: parent.width; textFormat: Text.PlainText; text: modelData.name; elide: Text.ElideMiddle }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: modelData.date + "   ·   " + page.status(modelData.stage)
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
